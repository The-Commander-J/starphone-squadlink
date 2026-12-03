#include "win/lang.h"

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace WinLang
{
	bool GermanWindows() { return (GetUserDefaultUILanguage() & 0x3FF) == LANG_GERMAN; }
}
