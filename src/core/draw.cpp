#include "core/draw.h"

#include <algorithm>
#include <cmath>

namespace Squad
{
	namespace
	{
		const Rgb kGreen{ 52, 150, 88 }, kGreenInk{ 79, 194, 122 }, kYellow{ 243, 198, 62 }, kYellowLine{ 184, 150, 47 }, kRed{ 214, 66, 44 },
			kRedInk{ 255, 106, 85 }, kGrey{ 74, 82, 94 }, kAvail{ 61, 95, 128 }, kAvailInk{ 143, 180, 217 }, kBlue{ 48, 128, 194 };
		const Rgb kSelBg{ 32, 52, 44 }, kButton{ 18, 30, 26 }, kButtonLine{ 46, 68, 58 }, kWarn{ 235, 120, 110 }, kPanelBg{ 18, 30, 26 };

		// ---- line icons: drawn on a 24 x 24 grid with one stroke width, so all four look alike ----
		struct Stroke
		{
			enum Kind { kSeg, kArc } kind;
			float ax, ay, bx, by;  // segment: a to b; arc: centre (ax, ay), radius bx, from angle ay2 to by2
			float r = 0, a0 = 0, a1 = 0;
		};

		Stroke Seg(float ax, float ay, float bx, float by) { return { Stroke::kSeg, ax, ay, bx, by }; }
		// angles in degrees, 0 = right, 90 = down (screen), counted clockwise
		Stroke Arc(float cx, float cy, float r, float a0, float a1) { return { Stroke::kArc, cx, cy, 0, 0, r, a0, a1 }; }

		float SegDist(float px, float py, float ax, float ay, float bx, float by)
		{
			const float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
			const float t = l > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l, 0.0f, 1.0f) : 0.0f;
			const float ex = px - (ax + t * dx), ey = py - (ay + t * dy);
			return std::sqrt(ex * ex + ey * ey);
		}

		float StrokeDist(const Stroke& k, float px, float py)
		{
			if (k.kind == Stroke::kSeg) return SegDist(px, py, k.ax, k.ay, k.bx, k.by);
			constexpr float kDeg = 3.14159265f / 180.0f;
			float a = std::atan2(py - k.ay, px - k.ax) / kDeg;
			while (a < k.a0) a += 360.0f;
			while (a >= k.a0 + 360.0f) a -= 360.0f;
			if (a <= k.a1) return std::fabs(std::hypot(px - k.ax, py - k.ay) - k.r);
			// past the ends: distance to the nearer end point
			const float e0x = k.ax + k.r * std::cos(k.a0 * kDeg), e0y = k.ay + k.r * std::sin(k.a0 * kDeg);
			const float e1x = k.ax + k.r * std::cos(k.a1 * kDeg), e1y = k.ay + k.r * std::sin(k.a1 * kDeg);
			return std::min(std::hypot(px - e0x, py - e0y), std::hypot(px - e1x, py - e1y));
		}

		std::vector<Stroke> GlyphStrokes(Glyph a_g)
		{
			switch (a_g) {
			case Glyph::kSummon:
				// a box, an arrow into its corner, a dashed box where it comes from
				return { Seg(3, 3, 15, 3), Seg(15, 3, 15, 15), Seg(15, 15, 3, 15), Seg(3, 15, 3, 3),
					Seg(6.5f, 6.5f, 11.5f, 11.5f), Seg(11.5f, 11.5f, 11.5f, 7.5f), Seg(11.5f, 11.5f, 7.5f, 11.5f),
					Seg(19, 9, 21, 9), Seg(21, 9, 21, 11), Seg(21, 14.5f, 21, 16.5f), Seg(21, 20, 21, 21), Seg(21, 21, 20, 21),
					Seg(16.5f, 21, 14.5f, 21), Seg(11, 21, 9, 21), Seg(9, 21, 9, 19) };
			case Glyph::kFollow:
				// an arrow down onto three people
				return { Seg(12, 0.5f, 12, 4.8f), Seg(9.8f, 2.6f, 12, 4.8f), Seg(14.2f, 2.6f, 12, 4.8f),
					Arc(12, 9.8f, 2.9f, 0, 360), Arc(12, 21.5f, 6, 180, 360),
					Arc(4.2f, 12, 2.2f, 0, 360), Arc(3.8f, 21.5f, 3.8f, 180, 262),
					Arc(19.8f, 12, 2.2f, 0, 360), Arc(20.2f, 21.5f, 3.8f, 278, 360) };
			case Glyph::kHold:
				// a map pin with a person in it
				return { Arc(12, 9.5f, 7.5f, 145, 395), Seg(5.87f, 13.83f, 12, 22.5f), Seg(18.13f, 13.83f, 12, 22.5f),
					Arc(12, 7.6f, 1.9f, 0, 360), Arc(12, 14.2f, 3.6f, 180, 360) };
			case Glyph::kInventory:
				// a crate seen from the corner
				return { Seg(12, 2, 21, 7), Seg(21, 7, 21, 17), Seg(21, 17, 12, 22), Seg(12, 22, 3, 17), Seg(3, 17, 3, 7),
					Seg(3, 7, 12, 2), Seg(3, 7, 12, 12), Seg(21, 7, 12, 12), Seg(12, 12, 12, 22) };
			case Glyph::kPlus: return { Seg(12, 4.5f, 12, 19.5f), Seg(4.5f, 12, 19.5f, 12) };
			case Glyph::kMinus: return { Seg(4.5f, 12, 19.5f, 12) };
			default: return {};
			}
		}

		// the icon in a box of a_size pixels at x, y (anti-aliased, 4 x 4 samples a pixel)
		void DrawGlyph(Canvas& c, Glyph a_g, int x, int y, int a_size, Rgb a_c)
		{
			const auto strokes = GlyphStrokes(a_g);
			if (strokes.empty() || a_size < 6) return;
			const float k = 24.0f / float(a_size);
			const float hw = std::max(1.0f, 0.6f * k);  // half the stroke in grid units (2 of 24; never thinner than ~1.2 px)
			for (int j = 0; j < a_size; ++j) {
				for (int i = 0; i < a_size; ++i) {
					int hits = 0;
					for (int sy = 0; sy < 4; ++sy) {
						for (int sx = 0; sx < 4; ++sx) {
							const float gx = (float(i) + (float(sx) + 0.5f) / 4.0f) * k, gy = (float(j) + (float(sy) + 0.5f) / 4.0f) * k;
							for (const Stroke& st : strokes) {
								if (StrokeDist(st, gx, gy) <= hw) {
									++hits;
									break;
								}
							}
						}
					}
					if (hits) c.Fill(x + i, y + j, 1, 1, a_c, float(hits) / 16.0f);
				}
			}
		}
		const Rgb kTitleGreen{ 62, 168, 100 };

		// the size everything scales with: the shorter side, on a landscape screen at most as if it were 1332 wide (a
		// nearly square screen keeps the proportions of 1332 x 737 and gets more room for the lists)
		float Ref(int W, int H) { return W > H ? std::min(float(H) * 1.07f, float(W) * 737.0f / 775.0f) : float(std::min(W, H)); }

		// the frame every page shares: header with the four-colour stripe, key help at the bottom where the phone
		// draws its own (8 % of its screen high, 1.5 % above the bottom; the phone's screen is ours plus its status bar)
		struct Geo
		{
			int   W = 0, H = 0;
			bool  wide = false;
			float s = 1;  // scale: 1 on a 737 pixel high landscape screen
			int   pad = 0;
			float hf = 0;  // header text size
			int   headerBottom = 0;
			int   promptTop = 0, promptH = 0;
			float pf = 0;
		};

		Geo G(int W, int H)
		{
			Geo g;
			g.W = W, g.H = H;
			g.wide = W > H;
			const float m = Ref(W, H);
			g.s = m / 737.0f;
			g.pad = int(m * 0.05f);
			g.hf = m * 0.075f;
			const int hy = int(float(H) * 0.018f);
			g.headerBottom = hy + int(g.hf * 1.22f) + std::max(3, H / 260) + int(18 * g.s);
			const float full = float(H) / 0.9235f;
			g.promptH = int(full * 0.08f);
			g.promptTop = H - g.promptH - int(full * 0.015f);
			g.pf = std::max(12.0f, std::min(full * 0.034f, 25.0f * g.s));
			return g;
		}

		void Header(Canvas& c, const Geo& g, const std::string& a_title, const std::string& a_right)
		{
			const int   hy = int(float(g.H) * 0.018f);
			const float cf = g.hf * 0.45f;
			const int   rw = a_right.empty() ? 0 : c.TextWidth(a_right, cf);
			const std::string title = c.Fit(a_title, g.hf, g.W - 2 * g.pad - rw - (rw ? int(30 * g.s) : 0));
			if (title == "SquadLink") {  // the app's name: "Link" in green
				const int x = g.pad + c.Text(g.pad, hy, "Squad", g.hf, kInk);
				c.Text(x, hy, "Link", g.hf, kTitleGreen);
			} else c.Text(g.pad, hy, title, g.hf, kInk);
			if (!a_right.empty()) c.Text(g.W - g.pad - rw, hy + int(g.hf * 0.45f), a_right, cf, kDim);
			const int sy = hy + int(g.hf * 1.22f), sw = std::max(8, int(Ref(g.W, g.H)) / 22);
			for (int i = 0; i < 4; ++i) c.Fill(g.pad + i * sw, sy, sw, std::max(3, g.H / 260), kStripe[i]);
		}

		void DrawPrompts(Canvas& c, const Geo& g, const Prompts& v, const std::string& a_left = "")
		{
			float pf = g.pf;
			auto  width = [&](float f) {
                int w = 0;
                for (const auto& [key, label] : v)
                    w += c.TextWidth(label, f) + c.TextWidth(key, f * 0.85f) + int(f * 0.8f) + int(f * 0.4f) + int(f * 1.1f);
                if (!a_left.empty()) w += c.TextWidth(a_left, f * 0.8f) + int(f);
                return w;
			};
			while (pf > 8.0f && width(pf) > g.W - 2 * g.pad) pf *= 0.94f;
			c.Fill(g.pad, g.promptTop, g.W - 2 * g.pad, 1, kLine);
			const int boxH = int(pf * 1.45f), by = g.promptTop + (g.promptH - boxH) / 2;
			int       x = g.W - g.pad;
			for (auto it = v.rbegin(); it != v.rend(); ++it) {
				x -= c.TextWidth(it->second, pf);
				c.Text(x, by + int(pf * 0.2f), it->second, pf, kInk);
				const int kw = c.TextWidth(it->first, pf * 0.85f) + int(pf * 0.8f);
				x -= kw + int(pf * 0.4f);
				c.Frame(x, by, kw, boxH, 2, kInk);
				c.Text(x + int(pf * 0.4f), by + int(pf * 0.28f), it->first, pf * 0.85f, kInk);
				x -= int(pf * 1.1f);
			}
			if (!a_left.empty()) c.Text(g.pad, by + int(pf * 0.3f), c.Fit(a_left, pf * 0.8f, std::max(0, x - g.pad - int(pf))), pf * 0.8f, kDim);
		}

		void Sel(Canvas& c, const Geo& g, int x, int y, int w, int h)
		{
			c.Fill(x, y, w, h, kSelBg);
			c.Frame(x, y, w, h, std::max(3, int(4 * g.s)), kInk);
		}


		// a dark green topographic map: contour lines of a smooth noise field (made once per screen size)
		float Noise(float x, float y)
		{
			auto h = [](int i, int j) {
				uint32_t n = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u;
				n = (n ^ (n >> 13)) * 1274126177u;
				return float((n ^ (n >> 16)) & 0xFFFF) / 65535.0f;
			};
			const int   i = int(std::floor(x)), j = int(std::floor(y));
			const float fx = x - float(i), fy = y - float(j);
			const float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
			const float a = h(i, j), b = h(i + 1, j), c = h(i, j + 1), d = h(i + 1, j + 1);
			return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
		}

		// the phone's status bar over a canvas page (StarPhone Pro Max src/ui.cpp StatusBar): the canvas gets the screen
		// under it, so from our height the screen's height and with it the bar's are found
		int StatusBarHeight(int a_h)
		{
			auto bar = [](int a_screenH) {
				const float H = float(a_screenH);
				return int(H * 0.018f) + int(std::max(14.0f, H * 0.04f) * 1.45f) + 1;
			};
			for (int sh = a_h; sh < a_h * 2 + 64; ++sh)
				if (sh - bar(sh) >= a_h) return sh - a_h;
			return 0;
		}

		const Image& Topo(int W, int H)
		{
			static Image img;
			if (img.w == W && img.h == H) return img;
			Canvas c(W, H);
			// the phone's own background (StarPhone Pro Max src/os/gfx.cpp FillBackground), row for row as it lies on the
			// screen: our picture starts under the status bar, so the gradient and the scan lines (every fourth screen row a
			// little lighter) are taken at the screen row, not at ours
			const int top = StatusBarHeight(H), screenH = H + top;
			auto      mix = [](Rgb a, Rgb b, float t) {
                return Rgb{ uint8_t(a.r + (b.r - a.r) * t), uint8_t(a.g + (b.g - a.g) * t), uint8_t(a.b + (b.b - a.b) * t) };
			};
			for (int y = 0; y < H; ++y) {
				const int sy = y + top;
				Rgb       row = mix(kBgTop, kBgBottom, float(sy) / float(screenH - 1));
				if (sy % 4 == 0) row = mix(row, kInk, 0.025f);
				c.Fill(0, y, W, 1, row);
			}
			const float k = 1.0f / (float(std::max(W, H)) / 5.0f);
			std::vector<float> f(std::size_t(W) * std::size_t(H));
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x) {
					const float fx = float(x) * k, fy = float(y) * k;
					f[std::size_t(y) * std::size_t(W) + std::size_t(x)] =
						Noise(fx, fy) * 0.6f + Noise(fx * 2.1f + 7.3f, fy * 2.1f + 1.7f) * 0.3f + Noise(fx * 4.3f + 3.1f, fy * 4.3f + 9.2f) * 0.1f;
				}
			// a line where the field crosses a level (every 1/14); every fifth level a little brighter
			for (int y = 1; y < H; ++y)
				for (int x = 1; x < W; ++x) {
					const float a = f[std::size_t(y) * std::size_t(W) + std::size_t(x)] * 14.0f;
					const float l = f[std::size_t(y) * std::size_t(W) + std::size_t(x - 1)] * 14.0f;
					const float t = f[std::size_t(y - 1) * std::size_t(W) + std::size_t(x)] * 14.0f;
					const int   la = int(std::floor(a));
					if (la != int(std::floor(l)) || la != int(std::floor(t))) c.Fill(x, y, 1, 1, Rgb{ 52, 96, 72 }, la % 5 == 0 ? 0.42f : 0.24f);
				}
			img = c.Take();
			return img;
		}

		void Begin(Canvas& c) { c.Cover(Topo(c.W(), c.H()), 0, 0, c.W(), c.H()); }

		// wrapped lines of a text; returns the y after them (a_maxLines < 0: no limit)
		int Para(Canvas& c, int x, int y, int w, const std::string& t, float f, Rgb col, int a_maxLines = 40)
		{
			// paragraphs ('\n') each wrapped on their own
			int left = a_maxLines;
			for (std::size_t ps = 0; ps <= t.size() && left > 0;) {
				std::size_t pe = t.find('\n', ps);
				if (pe == std::string::npos) pe = t.size();
				const auto lines = c.Wrap(t.substr(ps, pe - ps), f, w, left);
				for (auto& l : lines) {
					c.Text(x, y, l, f, col);
					y += int(f * 1.42f);
				}
				left -= std::max(1, int(lines.size()));
				if (lines.empty()) y += int(f * 1.42f);
				ps = pe + 1;
			}
			return y + int(f * 0.5f);
		}

		Rgb CondColor(Condition a_c)
		{
			switch (a_c) {
			case Condition::kNominal: return kGreen;
			case Condition::kCaution: return kYellow;
			case Condition::kCritical:
			case Condition::kDown: return kRed;
			default: return kGrey;
			}
		}

		Rgb CondInk(Condition a_c)
		{
			switch (a_c) {
			case Condition::kNominal: return kGreenInk;
			case Condition::kCaution: return kYellow;
			case Condition::kCritical:
			case Condition::kDown: return kRedInk;
			default: return kDim;
			}
		}

		int ChipWidth(Canvas& c, const std::string& a_text, float f) { return std::max(c.TextWidth(a_text, f) + int(f * 1.2f), int(f * 5.6f)); }

		// a status chip: frame and text in the colour, DOWN filled red; returns its width
		int Chip(Canvas& c, int a_right, int y, const std::string& a_text, Condition a_cond, bool a_active, bool a_locked, float f)
		{
			Rgb       line = CondColor(a_cond), ink = CondInk(a_cond);
			if (a_cond == Condition::kCaution) line = kYellowLine;
			if (!a_active) line = a_locked ? kGrey : kAvail, ink = a_locked ? kDim : kAvailInk;
			const int w = ChipWidth(c, a_text, f), h = int(f * 1.75f);
			const int x = a_right - w;
			if (a_active && a_cond == Condition::kDown) {
				c.Fill(x, y, w, h, kRed);
				ink = kInk;
			} else {
				c.Frame(x, y, w, h, 2, line);
			}
			c.TextCentered(x + w / 2, y + int(f * 0.32f), a_text, f, ink);
			return w;
		}

		// crossed swords as two strokes (no icon font needed)
		void Swords(Canvas& c, int cx, int cy, int r, Rgb col)
		{
			const int t = std::max(2, r / 5);
			for (int i = -r; i <= r; ++i) {
				c.Fill(cx + i - t / 2, cy + i - t / 2, t, t, col);
				c.Fill(cx + i - t / 2, cy - i - t / 2, t, t, col);
			}
		}

		// a text that does not fit runs through, one character every fourth step (two fifths of a second)
		std::string Marquee(Canvas& c, const std::string& a_text, float f, int w, int a_phase)
		{
			if (c.TextWidth(a_text, f) <= w || a_phase < 0) return c.Fit(a_text, f, w);
			const std::string loop = a_text + "     ";
			std::vector<std::size_t> starts;  // code point starts
			for (std::size_t i = 0; i < loop.size(); ++i)
				if ((static_cast<unsigned char>(loop[i]) & 0xC0) != 0x80) starts.push_back(i);
			const std::size_t k = starts[std::size_t(a_phase / 4) % starts.size()];
			std::string       t = loop.substr(k) + loop.substr(0, k);
			while (!t.empty() && c.TextWidth(t, f) > w) {
				std::size_t e = t.size() - 1;
				while (e > 0 && (static_cast<unsigned char>(t[e]) & 0xC0) == 0x80) --e;
				t.erase(e);
			}
			return t;
		}

		// a heart monitor: a moving ECG trace, calm and green on stand-by, faster and higher in combat, yellow when
		// wounded, red and racing when critical, a flat line when down; grey and flat for members not in the squad
		// for robots: the power core on an oscilloscope. A clean sine on stand-by, faster and higher in combat, rippled
		// when damaged, noisy with drop-outs when critical, a flat line and OFFLINE when down.
		void CoreScope(Canvas& c, int x, int y, int w, int h, const Detail& d, float s)
		{
			const bool flat = !d.active || d.cond == Condition::kDown;
			Rgb        col = !d.active ? kGrey : d.cond == Condition::kNominal ? Rgb{ 90, 200, 230 } : CondInk(d.cond);
			if (d.active && d.cond == Condition::kNominal && d.combat) col = Rgb{ 243, 160, 62 };
			auto noise = [](int a, int b) {
				uint32_t n = uint32_t(a) * 374761393u + uint32_t(b) * 668265263u;
				n = (n ^ (n >> 13)) * 1274126177u;
				return float((n ^ (n >> 16)) & 0xFFFF) / 32767.5f - 1.0f;
			};
			float cycles = 3.0f, amp = 0.35f, ripple = 0.0f, jitter = 0.0f;
			if (d.active) {
				if (d.cond == Condition::kCaution) ripple = 0.25f, amp = 0.42f;
				if (d.cond == Condition::kCritical) ripple = 0.3f, jitter = 0.18f, amp = 0.5f;
				if (d.combat) cycles = 5.0f, amp += 0.2f;
			}
			const float t = float(d.phase) * 0.1f;  // seconds
			const int   mid = y + h * 3 / 5, th = std::max(2, int(2.5f * s));
			int         lastY = -1;
			for (int i = 0; i < w - 4; ++i) {
				const float u = float(i) / float(w);
				float       v = 0;
				if (!flat) {
					v = std::sin((u * cycles - t * 0.8f) * 6.2832f) + ripple * std::sin((u * cycles * 7.0f - t * 3.1f) * 6.2832f);
					if (jitter > 0) {
						v += jitter * noise(i / 3, d.phase);
						if (noise(i / 25, d.phase / 3) > 0.75f) v = 0;  // drop-outs
					}
				}
				const int py = mid - int(v * amp * float(h) * 0.45f);
				const int y0 = lastY < 0 ? py : std::min(lastY, py), y1 = lastY < 0 ? py : std::max(lastY, py);
				c.Fill(x + 2 + i, y0 - th / 2, 1, y1 - y0 + th, col, 0.35f + 0.65f * u);
				lastY = py;
			}
			// a chip symbol and the core's output, top left
			if (h > int(40 * s)) {
				const int r = int(7 * s), cx = x + int(10 * s) + r, cy = y + int(10 * s) + r / 2;
				c.Frame(cx - r, cy - r, 2 * r, 2 * r, std::max(1, int(2 * s)), col);
				c.Fill(cx - r / 3, cy - r / 3, 2 * (r / 3) + 1, 2 * (r / 3) + 1, col);
				for (int k = -1; k <= 1; ++k) {
					const int o = k * r / 2, p = std::max(1, int(1.5f * s)), l = int(3 * s);
					c.Fill(cx + o, cy - r - l, p, l, col), c.Fill(cx + o, cy + r, p, l, col);
					c.Fill(cx - r - l, cy + o, l, p, col), c.Fill(cx + r, cy + o, l, p, col);
				}
				std::string label = "OFFLINE";
				if (!flat) {
					const float pct = d.health >= 0 ? d.health * 100.0f : 100.0f;
					const int   shown = std::clamp(int(std::lround(pct + (d.combat ? 1.5f : 0.6f) * std::sin(float(d.phase) * 0.23f))), 0, 100);
					label = "CORE " + std::to_string(shown) + " %";
				}
				c.Text(cx + r + int(12 * s), y + int(6 * s), label, 17.0f * s, col);
			}
		}

		void Monitor(Canvas& c, int x, int y, int w, int h, const Detail& d, float s)
		{
			c.Fill(x, y, w, h, Rgb{ 8, 16, 13 });
			c.Frame(x, y, w, h, 1, Rgb{ 40, 62, 52 });
			for (int gx = x + int(24 * s); gx < x + w; gx += int(24 * s)) c.Fill(gx, y + 1, 1, h - 2, Rgb{ 20, 36, 29 });
			for (int gy = y + int(24 * s); gy < y + h; gy += int(24 * s)) c.Fill(x + 1, gy, w - 2, 1, Rgb{ 20, 36, 29 });
			if (d.robot) return CoreScope(c, x, y, w, h, d, s);
			const bool flat = !d.active || d.cond == Condition::kDown;
			Rgb        col = !d.active ? kGrey : CondInk(d.cond);
			if (d.active && d.cond == Condition::kNominal && d.combat) col = Rgb{ 243, 160, 62 };
			// heart rate and spike height (0..1); the box shows three seconds, one step (a redraw) is a tenth of a second.
			// Every member has a heart of their own (from the id): rate, height and the shape of the waves differ.
			auto  hash = [](uint32_t x, uint32_t k) { x ^= k * 0x9E3779B9u; x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16; return float(x & 0xFFFF) / 65535.0f; };
			const uint32_t id = d.seed;
			float bpm = 56 + 26 * hash(id, 1), amp = 0.3f + 0.3f * hash(id, 2);
			if (d.active) {
				if (d.cond == Condition::kCaution) bpm += 24, amp += 0.15f;
				if (d.cond == Condition::kCritical) bpm += 60, amp += 0.38f;
				if (d.combat) bpm += 26 + 10 * hash(id, 3), amp += 0.22f;
			}
			amp = std::min(0.95f, amp);
			const float pH = 0.08f + 0.12f * hash(id, 4), tH = 0.16f + 0.2f * hash(id, 5);
			const float qrs = 0.85f + 0.3f * hash(id, 6), sD = 0.12f + 0.3f * hash(id, 7);
			// a sweep like a real monitor: the trace stands still, a bright head writes it from left to right and wipes
			// the old sweep just ahead of it. About 2.5 cm a second: in a narrow box fewer seconds, so the spikes stay
			// wide enough to draw cleanly.
			const float period = 60.0f / bpm;                                          // seconds a beat
			const float pps = std::max(30.0f, 62.0f * s);                              // pixels a second
			const float span = float(w - 4) / pps;                                     // seconds across the box
			const float now = (d.time >= 0 ? d.time : float(d.phase) * 0.1f) + hash(id, 8) * 40.0f;  // seconds
			const float k = std::min(1.0f, period / 0.62f);                            // a fast heart: a shorter beat
			const int   mid = y + h * 3 / 5, t = std::max(2, int(2.2f * s));
			auto        wave = [&](float a_t) {  // a_t: seconds; returns about -0.3..1 (up is positive)
                if (flat) return 0.0f;
                const float beatNo = std::floor(a_t / period);
                const float b = (a_t - beatNo * period) / k;  // seconds into this beat (scaled)
                // each beat a little different, like a real one
                const float var = 1.0f + 0.06f * (hash(id ^ uint32_t(int64_t(beatNo) & 0xFFFFFFFF), 11) - 0.5f);
                auto bell = [](float x) { return x <= 0 || x >= 1 ? 0.0f : std::sin(x * 3.14159f) * std::sin(x * 3.14159f); };
                float v = 0.0f;
                v += pH * bell(b / 0.09f);                                                       // P
                const float q0 = 0.16f, qw = 0.025f * qrs, rw = 0.03f * qrs, sw = 0.035f * qrs;
                if (b >= q0 && b < q0 + qw) v -= 0.12f * (b - q0) / qw;                          // Q
                else if (b >= q0 + qw && b < q0 + qw + rw) v += -0.12f + 1.12f * var * (b - q0 - qw) / rw;  // R up
                else if (b >= q0 + qw + rw && b < q0 + qw + 2 * rw)                              // R down
                    v += var - (var + sD) * (b - q0 - qw - rw) / rw;
                else if (b >= q0 + qw + 2 * rw && b < q0 + qw + 2 * rw + sw)                     // S back to the line
                    v += -sD + sD * (b - q0 - qw - 2 * rw) / sw;
                v += tH * std::pow(bell((b - 0.36f) / 0.2f), 0.8f);                              // T
                return v + 0.015f * std::sin(a_t * 1.7f);                                         // breathing
			};
			// the head and the start of this sweep
			const float sweep = std::floor(now / span) * span;
			const int   head = int((now - sweep) * pps);
			const int   gap = std::max(4, int(10 * s));
			const float sub = 1.0f / pps;
			int         lastY = -1;
			for (int i = 0; i < w - 4; ++i) {
				if (i > head && i <= head + gap) {  // wiped
					lastY = -1;
					continue;
				}
				// this column's time: this sweep left of the head, the last one right of it
				const float t0 = (i <= head ? sweep : sweep - span) + float(i) / pps;
				// the highest and lowest point within the column: spikes always reach their full height
				float lo = 1e9f, hi = -1e9f;
				for (int k2 = 0; k2 <= 6; ++k2) {
					const float v = wave(t0 + sub * float(k2) / 6.0f);
					lo = std::min(lo, v), hi = std::max(hi, v);
				}
				const float scale = amp * float(h) * 0.55f;
				int         y0 = mid - int(std::lround(hi * scale)), y1 = mid - int(std::lround(lo * scale));
				if (lastY >= 0) y0 = std::min(y0, lastY), y1 = std::max(y1, lastY);
				// older is dimmer: just behind the head the brightest
				const int   age = i <= head ? head - i : head + (w - 4) - i;
				const float a = 0.3f + 0.7f * (1.0f - float(age) / float(w));
				c.Fill(x + 2 + i, y0 - t / 2, 1, y1 - y0 + t, col, a);
				lastY = mid - int(std::lround(wave(t0 + sub) * scale));
			}
			// the head: a bright dot
			if (head >= 0 && head < w - 4) {
				const int hy0 = mid - int(std::lround(wave(now) * amp * float(h) * 0.55f));
				c.Fill(x + 2 + head - t / 2, hy0 - t, t + 1, 2 * t, Rgb{ 230, 255, 236 }, 0.85f);
			}
			// a heart that beats with the trace and the rate (it wavers a little), top left
			if (h > int(40 * s)) {
				const float f = 17.0f * s;
				const float rAt = (0.16f + 0.025f + 0.03f) * std::min(1.0f, period / 0.62f);  // the R peak, seconds into a beat
				const float since = std::fmod(now - rAt + period * 8.0f, period) / period;       // 0 just after a beat
				// the heart grows from its own centre right after a beat and settles again
				const float beat = flat ? 0.0f : std::exp(-since * 14.0f);
				const float rmax = 8.0f * s;
				const int   r = std::max(2, int((flat ? 5.0f : 6.0f + 2.0f * beat) * s));
				const int   hx = x + int(10 * s) + int(rmax), hy = y + int(10 * s) + int(rmax * 0.55f);
				// two circles and a triangle
				const float rr = float(r);
				for (int yy = -r; yy <= int(rr * 1.2f); ++yy)  // the shape spans -r .. 1.15 r around hy
					for (int xx = -r - 1; xx <= r + 1; ++xx) {
						const float fx = float(xx), fy = float(yy), cr = rr * 0.56f;
						const bool  left = (fx + rr * 0.5f) * (fx + rr * 0.5f) + (fy + rr * 0.1f) * (fy + rr * 0.1f) <= cr * cr;
						const bool  right = (fx - rr * 0.5f) * (fx - rr * 0.5f) + (fy + rr * 0.1f) * (fy + rr * 0.1f) <= cr * cr;
						const bool  tri = fy >= 0 && fy <= rr * 1.15f && std::abs(fx) <= rr * 1.04f * (1.0f - fy / (rr * 1.15f));
						if (left || right || tri) c.Fill(hx + xx, hy + yy, 1, 1, col);
					}
				std::string num = "--";
				if (!flat) {
					const int shown = int(std::lround(bpm + 3.0f * std::sin(float(d.phase) * 0.07f + hash(id, 10) * 6.0f)));
					num = std::to_string(shown);
				}
				c.Text(hx + int(rmax) + int(10 * s), y + int(6 * s), num + (flat ? "" : " BPM"), f, col);
			}
		}

		// a warning triangle (filled, with "!") of height h, its top at y
		void Warning(Canvas& c, int cx, int y, int h, Rgb a_fill, Rgb a_mark)
		{
			for (int r = 0; r < h; ++r) {
				const int half = int(float(r + 1) * 0.58f);
				c.Fill(cx - half, y + r, 2 * half + 1, 1, a_fill);
			}
			const int t = std::max(2, h / 9);
			c.Fill(cx - t / 2, y + h * 2 / 5, t, h * 3 / 10, a_mark);
			c.Fill(cx - t / 2, y + h * 4 / 5 - t / 2, t, t, a_mark);
		}

		void DrawButton(Canvas& c, const Geo& g, int x, int y, int w, int h, const Button& b, bool a_sel, float f)
		{
			if (a_sel) Sel(c, g, x, y, w, h);
			else {
				c.Fill(x, y, w, h, kButton);
				c.Frame(x, y, w, h, 1, kButtonLine);
			}
			const Rgb ink = !b.enabled ? Rgb{ 92, 100, 112 } : b.danger ? kWarn : b.good ? kGreenInk : kInk;
			if (b.glyph == Glyph::kNone || b.label.empty()) {
				c.TextCentered(x + w / 2, y + (h - int(f * 1.2f)) / 2, c.Fit(b.label, f, w - int(f)), f, ink);
				return;
			}
			// icon and label centred together (the icon alone when the label does not fit)
			const int   gs = int(f * 1.15f), gap = int(f * 0.4f);
			std::string label = c.Fit(b.label, f, w - int(f) - gs - gap);
			if (w - int(f) < gs + gap + int(f * 2)) label.clear();
			const int tw = label.empty() ? 0 : c.TextWidth(label, f), total = gs + (label.empty() ? 0 : gap + tw);
			const int gx = x + (w - total) / 2;
			DrawGlyph(c, b.glyph, gx, y + (h - gs) / 2, gs, ink);
			if (!label.empty()) c.Text(gx + gs + gap, y + (h - int(f * 1.2f)) / 2, label, f, ink);
		}

		int ButtonWidth(Canvas& c, const Button& b, float f)
		{
			const int glyph = b.glyph != Glyph::kNone ? int(f * 1.15f) + int(f * 0.4f) : 0;
			return c.TextWidth(b.label, f) + glyph + int(f * 2.1f);
		}
	}

	void AvatarSize(int a_w, int a_h, int& a_aw, int& a_ah)
	{
		const float s = Ref(a_w, a_h) / 737.0f;
		a_aw = int(176 * s);
		a_ah = int(220 * s);
	}

	Image DrawSquad(const SquadScene& v, int W, int H)
	{
		Canvas      c(W, H);
		const Geo   g = G(W, H);
		const float s = g.s;
		Begin(c);
		Header(c, g, v.header, v.right);
		if (!v.combatLabel.empty()) {
			// the squad's state left of the count: red "IN COMBAT" with crossed swords, else green "STAND-BY"
			const float cf = g.hf * 0.45f, pf = 16.0f * s;
			const int   rw = c.TextWidth(v.right, cf);
			const auto& label = v.combat ? v.combatLabel : v.idleLabel;
			const int   pw = c.TextWidth(label, pf) + int(v.combat ? 46 * s : 28 * s), ph = int(30 * s);
			const int   px = W - g.pad - rw - int(16 * s) - pw, py = int(float(H) * 0.018f) + int(g.hf * 0.45f) - int(3 * s);
			if (v.combat) {
				const int th = int(28 * s);
				Warning(c, px - int(22 * s), py + (ph - th) / 2, th, kRed, kInk);
				c.Fill(px, py, pw, ph, kRed);
				Swords(c, px + int(16 * s), py + ph / 2, int(6 * s), kInk);
				c.Text(px + int(32 * s), py + int(6 * s), label, pf, kInk);
			} else {
				c.Frame(px, py, pw, ph, std::max(1, int(2 * s)), kGreen);
				c.Text(px + int(14 * s), py + int(6 * s), label, pf, kGreenInk);
			}
		}

		// the squad's commands
		int         y = g.headerBottom;
		const float bf = 17.0f * s;
		const int   bh = int(38 * s);
		{
			int x = g.pad;
			if (!v.squadLabel.empty() && g.wide && W >= 900) {  // a small screen: no room for the label
				const auto lines = c.Wrap(v.squadLabel, 15.0f * s, int(100 * s), 2);
				int        ly = y + bh / 2 - int(lines.size()) * int(8 * s);
				for (const auto& l : lines) c.Text(x, ly, l, 15.0f * s, kDim), ly += int(16 * s);
				x += int(110 * s);
			}
			// the settings button at the right end
			int right = W - g.pad;
			if (!v.settingsLabel.empty()) {
				// a gear (Segoe icon font), else the word
				const int sw = bh;
				right -= sw;
				DrawButton(c, g, right, y, sw, bh, Button{ "", true, false }, v.settingsSel, bf);
				if (!c.Icon(0xE713, right + sw / 2, y + bh / 2, 22.0f * s, kInk))
					c.TextCentered(right + sw / 2, y + (bh - int(24.0f * s * 1.2f)) / 2, "\xE2\x9A\x99", 24.0f * s, kInk);  // ⚙
				right -= int(10 * s);
			}
			for (int i = 0; i < int(v.buttons.size()); ++i) {
				int bw = ButtonWidth(c, v.buttons[std::size_t(i)], bf);
				if (x + bw > right) bw = std::max(int(40 * s), right - x);
				if (bw <= int(40 * s)) break;
				DrawButton(c, g, x, y, bw, bh, v.buttons[std::size_t(i)], i == v.button, bf);
				x += bw + int(10 * s);
			}
		}
		y += bh + int(18 * s);

		// tabs
		const int listW = g.wide ? int(float(W) * (W < 900 ? 0.42f : 0.36f)) : W - 2 * g.pad;
		{
			const int n = std::max(1, int(v.tabs.size())), tw = listW / n;
			for (int i = 0; i < int(v.tabs.size()); ++i) {
				const int x = g.pad + i * tw;
				c.TextCentered(x + tw / 2, y, c.Fit(v.tabs[std::size_t(i)], 19.0f * s, tw - 8), 19.0f * s, i == v.tab ? kInk : kDim);
				c.Fill(x, y + int(32 * s), tw, i == v.tab ? std::max(3, int(3 * s)) : 1, i == v.tab ? kInk : kLine);
			}
		}
		y += int(44 * s);

		// the list
		const int areaTop = y, areaBottom = g.promptTop - int(12 * s);
		const int rowH = int(60 * s), headH = int(30 * s), gap = int(6 * s);
		std::vector<int> ry(v.rows.size());
		int              total = 0;
		for (std::size_t i = 0; i < v.rows.size(); ++i) {
			ry[i] = total;
			total += v.rows[i].heading ? headH : rowH + gap;
		}
		int off = 0;
		if (v.sel >= 0 && v.sel < int(v.rows.size())) {
			const int selEnd = ry[std::size_t(v.sel)] + rowH + gap;
			off = std::max(0, selEnd - (areaBottom - areaTop));
			// keep the heading above the first rows in view
			if (v.sel <= 1) off = 0;
		}
		if (v.rows.empty() && !v.empty.empty()) Para(c, g.pad, areaTop + int(14 * s), listW, v.empty, 19.0f * s, kDim, 6);
		c.Clip(areaTop, areaBottom);
		int selY = -1;
		for (std::size_t i = 0; i < v.rows.size(); ++i) {
			const Row& r = v.rows[i];
			const int  top = areaTop + ry[i] - off;
			if (top > areaBottom || top + rowH < areaTop) continue;
			if (r.heading) {
				// small capitals in the group's colour, a rule to the count
				const Rgb hc = r.tinted ? r.tint : kDim;
				const int tw = c.TextWidth(r.name, 15.0f * s);
				const int cw = r.count.empty() ? 0 : c.TextWidth(r.count, 15.0f * s);
				c.Text(g.pad, top + int(8 * s), c.Fit(r.name, 15.0f * s, listW - cw - int(20 * s)), 15.0f * s, hc);
				if (!r.count.empty()) c.Text(g.pad + listW - cw, top + int(8 * s), r.count, 15.0f * s, kDim);
				const int lx = g.pad + tw + int(10 * s), rx = g.pad + listW - cw - int(10 * s);
				if (rx > lx) c.Fill(lx, top + int(17 * s), rx - lx, 1, r.tinted ? r.tint : kLine, r.tinted ? 0.5f : 1.0f);
				continue;
			}
			const bool sel = int(i) == v.sel;
			if (sel) {
				selY = top;
				const bool menu = v.menu.open;
				c.Fill(g.pad, top, listW, rowH, kSelBg);
				c.Frame(g.pad, top, listW, rowH, std::max(3, int(3 * s)), r.active && (r.cond == Condition::kCritical || r.cond == Condition::kDown) ? kRed : menu ? kLine : kInk);
			}
			const Rgb bar = r.tinted ? r.tint : r.active ? CondColor(r.cond) : kGrey;
			c.Fill(g.pad, top, int(7 * s), rowH, bar, r.active ? 1.0f : 0.8f);
			const float nf = 21.0f * s, sf = 16.0f * s;
			const Rgb   nameInk = r.active ? kInk : r.locked ? Rgb{ 110, 118, 128 } : Rgb{ 190, 196, 204 };
			const int   chipR = g.pad + listW - int(12 * s);
			int         right = chipR;
			if (!r.chip.empty()) right -= Chip(c, chipR, top + int(19 * s), r.chip, r.cond, r.active, r.locked, 12.0f * s) + int(8 * s);
			if (r.combat) {
				Swords(c, right - int(10 * s), top + rowH / 2, int(7 * s), kRedInk);
				right -= int(28 * s);
			}
			const int tx = g.pad + int(22 * s), tw = right - tx - int(6 * s);
			c.Text(tx, top + int(8 * s), Marquee(c, r.name, nf, tw, sel ? v.detail.phase : -1), nf, nameInk);
			c.Text(tx, top + int(35 * s), c.Fit(r.sub, sf, tw), sf, r.locked ? Rgb{ 100, 108, 118 } : kDim);
		}
		c.NoClip();
		if (off > 0) c.Fill(g.pad + listW + int(6 * s), areaTop, int(5 * s), int(5 * s), kDim);
		if (total - off > areaBottom - areaTop) c.Fill(g.pad + listW + int(6 * s), areaBottom - int(5 * s), int(5 * s), int(5 * s), kDim);

		// the detail panel
		const Detail& d = v.detail;
		if (g.wide && d.show) {
			const int px = g.pad + listW + int(30 * s), pw = W - g.pad - px, py = areaTop - int(44 * s) + int(6 * s), ph = areaBottom - py;
			c.Fill(px, py, pw, ph, kPanelBg, 0.82f);  // the map shows through a little
			const Rgb edge = d.active && (d.cond == Condition::kCritical || d.cond == Condition::kDown) ? kRed : kYellow;  // yellow, red when critical
			c.Fill(px, py, std::max(3, int(4 * s)), ph, edge);
			if (d.squad) {
				// a saved squad: the name in its colour, a line about it, the members as tiles, a hint
				const int x = px + int(24 * s), tw0 = pw - int(44 * s);
				int       y = py + int(16 * s);
				c.Text(x, y, Marquee(c, d.name, 30.0f * s, tw0, d.phase), 30.0f * s, d.tint);
				y += int(44 * s);
				c.Text(x, y, c.Fit(d.sub, 17.0f * s, tw0), 17.0f * s, d.active ? kInk : kDim);
				y += int(40 * s);
				const int gap = int(12 * s), perRow = std::max(1, std::min(4, (tw0 + gap) / (int(80 * s) + gap)));
				const int tw = std::min(int(96 * s), (tw0 - (perRow - 1) * gap) / perRow), th = tw * 5 / 4;
				int       k = 0;
				for (const auto& t : d.tiles) {
					const int tx = x + (k % perRow) * (tw + gap), ty = y + (k / perRow) * (th + int(34 * s));
					if (ty + th + int(24 * s) > py + ph) break;
					if (!t.avatar.Empty()) c.Cover(t.avatar, tx, ty, tw, th);
					else {
						c.VGradient(tx, ty, tw, th, t.active ? Rgb{ 32, 50, 43 } : Rgb{ 26, 34, 38 }, t.active ? Rgb{ 15, 25, 21 } : Rgb{ 18, 24, 28 });
						c.TextCentered(tx + tw / 2, ty + int(th * 0.2f), t.initials, float(th) * 0.32f, t.active ? Rgb{ 86, 112, 100 } : Rgb{ 80, 88, 100 });
					}
					c.Frame(tx, ty, tw, th, 1, Rgb{ 58, 67, 80 });
					if (t.active) c.Fill(tx, ty + th - std::max(3, int(5 * s)), tw, std::max(3, int(5 * s)), CondColor(t.cond));
					else c.Fill(tx, ty, tw, th, Rgb{ 0, 0, 0 }, 0.35f);  // not along: dimmed
					const std::string first = t.name.substr(0, t.name.find(' '));
					c.TextCentered(tx + tw / 2, ty + th + int(5 * s), c.Fit(first, 15.0f * s, tw + gap), 15.0f * s, t.active ? kInk : kDim);
					++k;
				}
				if (!d.tiles.empty()) y += ((int(d.tiles.size()) + perRow - 1) / perRow) * (th + int(34 * s)) + int(8 * s);
				if (!d.hint.empty() && y + int(24 * s) < py + ph)
					Para(c, x, y, tw0, d.hint, 16.0f * s, kDim, std::max(1, (py + ph - y - int(6 * s)) / int(23 * s)));
			} else {
			// the avatar top left, the name and a heart monitor right of it, the facts under it
			int aw = 0, ah = 0;
			AvatarSize(W, H, aw, ah);
			if (aw > pw * 2 / 5) aw = pw * 2 / 5, ah = aw * 5 / 4;  // a narrow panel: room for the name and the monitor
			const int rowsH = (d.condLabel.empty() ? 0 : int(42 * s)) + int(d.rows.size()) * int(32 * s) + int(24 * s) +
			                  (pw < int(440 * s) ? int(72 * s) : 0);  // narrow: the name above
			if (int(16 * s) + ah + rowsH > ph) {  // a low panel: a smaller avatar
				const int fit = std::max(int(80 * s), ph - rowsH - int(16 * s));
				aw = aw * fit / ah, ah = fit;
			}
			// a narrow panel (small screens): the name across the top, the avatar and the monitor under it
			const bool narrow = pw < int(440 * s);
			const int  ax = px + int(24 * s), nameH = narrow ? int(72 * s) : 0, ay = py + int(16 * s) + nameH;
			if (narrow) {
				const int nw = px + pw - ax - int(20 * s);
				c.Text(ax, py + int(12 * s), Marquee(c, d.name, 28.0f * s, nw, d.phase), 28.0f * s, kInk);
				c.Text(ax, py + int(50 * s), c.Fit(d.sub, 17.0f * s, nw), 17.0f * s, kDim);
			}
			if (!d.avatar.Empty()) c.Cover(d.avatar, ax, ay, aw, ah);
			else {
				c.VGradient(ax, ay, aw, ah, Rgb{ 32, 50, 43 }, Rgb{ 15, 25, 21 });
				c.TextCentered(ax + aw / 2, ay + ah / 2 - int(ah / 6), d.initials, float(ah) * 0.27f, Rgb{ 86, 112, 100 });
			}
			const bool hot = d.active && d.combat;
			c.Frame(ax, ay, aw, ah, hot ? 2 : 1, hot ? CondColor(d.cond) : Rgb{ 58, 67, 80 });

			const int tx = ax + aw + int(narrow ? 14 * s : 22 * s), tw = px + pw - tx - int(20 * s);
			int       ty = ay;
			if (!narrow) {
				c.Text(tx, ty, Marquee(c, d.name, 28.0f * s, tw, d.phase), 28.0f * s, kInk);
				ty += int(40 * s);
				c.Text(tx, ty, c.Fit(d.sub, 17.0f * s, tw), 17.0f * s, kDim);
				ty += int(32 * s);
			}
			// the monitor, and the health bar under it, flush with the avatar's bottom
			{
				const int segs = 16, gapS = std::max(2, int(3 * s)), barH = int(13 * s), barY = ay + ah - barH;
				const int segW = (tw - (segs - 1) * gapS) / segs, barW = segW * segs + (segs - 1) * gapS;
				if (tw > int(60 * s) && barY - int(6 * s) - ty > int(50 * s)) Monitor(c, tx, ty, barW, barY - int(6 * s) - ty, d, s);
				const int on = !d.active || d.health < 0 || d.cond == Condition::kDown ? 0
				             : std::clamp(int(std::ceil(d.health * float(segs) - 0.01f)), 1, segs);
				for (int k = 0; k < segs; ++k) c.Fill(tx + k * (segW + gapS), barY, segW, barH, k < on ? CondColor(d.cond) : Rgb{ 36, 46, 44 });
			}

			// the facts across the panel
			const int fx = ax, fw = px + pw - fx - int(20 * s);
			ty = ay + ah + int(20 * s);
			const float lf = 17.0f * s, vf = 20.0f * s;
			int         lw = c.TextWidth("Entfernung", lf);  // the longest label: the values line up for everyone
			for (const auto& [label, value] : d.rows) lw = std::max(lw, c.TextWidth(label, lf));
			if (!d.condLabel.empty()) lw = std::max(lw, c.TextWidth(d.condLabel, lf));
			lw = std::min(lw + int(24 * s), fw / 2);
			if (!d.condLabel.empty()) {
				c.Text(fx, ty + int(3 * s), c.Fit(d.condLabel, lf, lw - int(6 * s)), lf, kDim);
				const int cw = Chip(c, fx + lw + ChipWidth(c, d.chip, 15.0f * s), ty, d.chip, d.cond, d.active, false, 15.0f * s);
				ty += int(42 * s);
			}
			for (int k = 0; k < int(d.rows.size()); ++k) {
				const auto& [label, value] = d.rows[std::size_t(k)];
				c.Text(fx, ty + int(3 * s), c.Fit(label, lf, lw - int(6 * s)), lf, kDim);
				c.Text(fx + lw, ty, c.Fit(value, vf, fw - lw), vf, k == d.hotRow ? kRedInk : kInk);
				ty += int(32 * s);
			}
			if (!d.hint.empty()) Para(c, fx, ty + int(8 * s), fw, d.hint, 16.0f * s, kDim, 3);
			}
			// the menu over the panel
			if (v.menu.open) {
				c.Fill(px, py, pw, ph, Rgb{ 0, 0, 0 }, 0.55f);
				const float mf = 19.0f * s;
				const int   ih = int(42 * s), mw = std::min(int(360 * s), pw);
				const int   mh = int(36 * s) + int(v.menu.items.size()) * ih + int(10 * s);
				const int   mx = g.pad + listW - int(10 * s);
				int         my = selY >= 0 ? selY + int(rowH * 0.8f) : py;
				my = std::clamp(my, py, std::max(py, areaBottom - mh));
				c.Fill(mx, my, mw, mh, Rgb{ 17, 31, 26 });
				c.Frame(mx, my, mw, mh, 2, kInk);
				c.Text(mx + int(18 * s), my + int(12 * s), c.Fit(v.menu.title, 15.0f * s, mw - int(36 * s)), 15.0f * s, kDim);
				int        iy = my + int(36 * s);
				const bool glyphs = std::any_of(v.menu.items.begin(), v.menu.items.end(), [](const Button& b) { return b.glyph != Glyph::kNone; });
				for (int k = 0; k < int(v.menu.items.size()); ++k) {
					const Button& b = v.menu.items[std::size_t(k)];
					if (k == v.menu.sel) {
						c.Fill(mx + 2, iy, mw - 4, ih, Rgb{ 34, 58, 47 });
						c.Frame(mx + 2, iy, mw - 4, ih, 2, kInk);
					}
					const Rgb ink = !b.enabled ? Rgb{ 92, 100, 112 } : b.danger ? kWarn : b.good ? kGreenInk : kInk;
					const int gs = int(24 * s), gx = mx + int(18 * s), tx = gx + (glyphs ? gs + int(12 * s) : 0);
					if (b.glyph != Glyph::kNone) DrawGlyph(c, b.glyph, gx, iy + (ih - gs) / 2, gs, ink);
					c.Text(tx, iy + int(10 * s), c.Fit(b.label, mf, mx + mw - int(18 * s) - tx), mf, ink);
					iy += ih;
				}
			}
		} else if (v.menu.open) {
			// upright: the menu as a box in the middle
			const float mf = 20.0f * s;
			const int   ih = int(44 * s), mw = W - 2 * g.pad, mh = int(40 * s) + int(v.menu.items.size()) * ih + int(10 * s);
			const int   mx = g.pad, my = std::max(areaTop, (areaTop + areaBottom - mh) / 2);
			c.Fill(0, 0, W, H, Rgb{ 0, 0, 0 }, 0.55f);
			c.Fill(mx, my, mw, mh, Rgb{ 17, 31, 26 });
			c.Frame(mx, my, mw, mh, 2, kInk);
			c.Text(mx + int(18 * s), my + int(12 * s), c.Fit(v.menu.title, 16.0f * s, mw - int(36 * s)), 16.0f * s, kDim);
			int        iy = my + int(40 * s);
			const bool glyphs = std::any_of(v.menu.items.begin(), v.menu.items.end(), [](const Button& b) { return b.glyph != Glyph::kNone; });
			for (int k = 0; k < int(v.menu.items.size()); ++k) {
				const Button& b = v.menu.items[std::size_t(k)];
				if (k == v.menu.sel) Sel(c, g, mx + 2, iy, mw - 4, ih);
				const Rgb ink = !b.enabled ? Rgb{ 92, 100, 112 } : b.danger ? kWarn : b.good ? kGreenInk : kInk;
				const int gs = int(24 * s), gx = mx + int(18 * s), tx = gx + (glyphs ? gs + int(12 * s) : 0);
				if (b.glyph != Glyph::kNone) DrawGlyph(c, b.glyph, gx, iy + (ih - gs) / 2, gs, ink);
				c.Text(tx, iy + int(10 * s), c.Fit(b.label, mf, mx + mw - int(18 * s) - tx), mf, ink);
				iy += ih;
			}
		}

		if (v.typing) {
			// a squad's name on the PC keyboard: a box in the middle
			c.Fill(0, 0, W, g.promptTop, Rgb{ 0, 0, 0 }, 0.55f);
			const float tf = 24.0f * s;
			const int   bw = std::min(W - 2 * g.pad, int(560 * s)), bh = int(150 * s);
			const int   bx = (W - bw) / 2, by = std::max(g.headerBottom, (g.headerBottom + g.promptTop - bh) / 2);
			c.Fill(bx, by, bw, bh, Rgb{ 17, 31, 26 });
			c.Frame(bx, by, bw, bh, 2, kInk);
			c.Text(bx + int(20 * s), by + int(14 * s), c.Fit(v.typingTitle, 16.0f * s, bw - int(40 * s)), 16.0f * s, kDim);
			const int fx = bx + int(20 * s), fy = by + int(46 * s), fw = bw - int(40 * s), fh = int(46 * s);
			c.Fill(fx, fy, fw, fh, kSelBg);
			c.Frame(fx, fy, fw, fh, std::max(2, int(3 * s)), kInk);
			// the end of the name when it is longer than the field
			std::string shown = v.typingText;
			const int   room = fw - int(30 * s);
			while (!shown.empty() && c.TextWidth(shown, tf) > room) {
				std::size_t n = 1;
				while (n < shown.size() && (uint8_t(shown[n]) & 0xC0) == 0x80) ++n;
				shown.erase(0, n);
			}
			const int tw = c.Text(fx + int(12 * s), fy + int(8 * s), shown, tf, kInk);
			if (v.caret) c.Fill(fx + int(12 * s) + tw + int(2 * s), fy + int(9 * s), std::max(2, int(2 * s)), int(28 * s), kInk);
			c.Text(bx + int(20 * s), fy + fh + int(10 * s), c.Fit(v.typingHint, 15.0f * s, bw - int(40 * s)), 15.0f * s, kDim);
		}

		DrawPrompts(c, g, v.prompts, v.promptsLeft);
		return c.Take();
	}

	Image DrawSettings(const SettingsScene& v, int W, int H)
	{
		Canvas    c(W, H);
		const Geo g = G(W, H);
		const float s = g.s;
		Begin(c);
		Header(c, g, v.header, "");
		int       y = g.headerBottom + int(4 * s);
		const int rh = int(54 * s);
		const int fit = std::max(1, (g.promptTop - int(60 * s) - y) / rh);
		const int top = std::clamp(v.sel - fit + 1, 0, std::max(0, int(v.rows.size()) - fit));
		for (int i = top; i < int(v.rows.size()) && i < top + fit; ++i) {
			const auto& [label, value] = v.rows[std::size_t(i)];
			if (i == v.sel) Sel(c, g, g.pad - int(10 * s), y - int(9 * s), W - 2 * g.pad + int(20 * s), rh - int(6 * s));
			c.Text(g.pad + int(4 * s), y, c.Fit(label, 22.0f * s, W / 2), 22.0f * s, kInk);
			if (!value.empty()) {
				const std::string vv = v.actionRow >= 0 && i >= v.actionRow ? value : "\xE2\x80\xB9  " + value + "  \xE2\x80\xBA";  // ‹ value ›
				c.Text(W - g.pad - int(4 * s) - c.TextWidth(vv, 21.0f * s), y, vv, 21.0f * s, i == v.sel ? kInk : kDim);
			}
			y += rh;
		}
		if (v.sel >= 0 && v.sel < int(v.hints.size()) && !v.hints[std::size_t(v.sel)].empty()) {
			const int hy = y + int(10 * s);
			const int end = Para(c, g.pad + int(4 * s), hy, W - 2 * g.pad - int(8 * s), v.hints[std::size_t(v.sel)], 18.0f * s, kDim, 3);
			c.Fill(g.pad - int(10 * s), hy - int(2 * s), std::max(2, int(3 * s)), std::max(int(20 * s), end - hy - int(4 * s)), kYellow);
		}
		if (!v.note.empty()) Para(c, g.pad, g.promptTop - int(46 * s), W - 2 * g.pad, v.note, 16.0f * s, kDim, 2);
		DrawPrompts(c, g, v.prompts);
		return c.Take();
	}

	Image DrawMessage(const MessageScene& v, int W, int H)
	{
		Canvas    c(W, H);
		const Geo g = G(W, H);
		Begin(c);
		Header(c, g, v.header, "");
		int y = g.headerBottom + int(30 * g.s);
		c.Text(g.pad, y, c.Fit(v.title, 27.0f * g.s, W - 2 * g.pad), 27.0f * g.s, kInk);
		y += int(50 * g.s);
		Para(c, g.pad, y, W - 2 * g.pad, v.text, 21.0f * g.s, kDim, 12);
		DrawPrompts(c, g, v.prompts);
		return c.Take();
	}
}
