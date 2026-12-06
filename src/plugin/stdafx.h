#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#ifdef FB2K_PLUGIN_BUILD
#include <helpers/foobar2000+atl.h>
#else
#include <windows.h>
#endif

#include <shlobj.h>
#include <shlwapi.h>
#include <mmsystem.h>
#include <urlmon.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
