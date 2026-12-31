#include <string_view>
// ps2x-gsbridge: the PCSX2 GS as a library for the native TimeSplitters 2 port (TS2 Recomp).
// Derived from pcsx2-gsrunner/Main.cpp (PCSX2 Dev Team, GPL-3.0+): host interface, configuration and the
// X11 window remain; instead of a dump file the port feeds packets live (GSDumpReplayer live mode).
// SPDX-License-Identifier: GPL-3.0+
// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <csignal>
#include <exception>
#include <cstdlib>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#include <dxgi1_6.h>
#endif

#include "fmt/format.h"

#include "common/Assertions.h"
#include "common/CocoaTools.h"
#include "common/Console.h"
#include "common/CrashHandler.h"
#include "common/FileSystem.h"
#include "common/Image.h"
// 15 Dec 2026: zero copy stays off (bridge 166 failed to load: its Vulkan half lives in a GSDeviceVK.cpp patch that the CI tree
// does not have, "undefined symbol ps2xVkSharedAlloc"). PS2X_NULLKOPIE_BAUEN=1 at build time turns it back on.
#if defined(ENABLE_VULKAN) && !defined(_WIN32) && !defined(__APPLE__) && defined(PS2X_NULLKOPIE_BAUEN)
#define PS2X_NULLKOPIE 1
// GSDeviceVK.cpp (patch): the Vulkan side of the zero copy path, kept there so the bridge needs no Vulkan/X11 headers
int ps2xVkSharedAlloc(unsigned long long bytes, int* fds, unsigned long long* sizes, unsigned char* uuid16);
class GSTexture;
bool ps2xVkSharedToTexture(GSTexture* tex, int slot, int width, int height);
#endif
#include "common/MemorySettingsInterface.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/SettingsWrapper.h"
#include "common/StringUtil.h"
#include "common/Threading.h"
#if defined(_M_X86) || defined(__x86_64__)
#include <immintrin.h>
#endif

#include "pcsx2/PrecompiledHeader.h"

#include "pcsx2/Achievements.h"
#include "pcsx2/CDVD/CDVD.h"
#include "pcsx2/GS.h"
#include "pcsx2/GS/GSCapture.h"
#include "pcsx2/GS/Renderers/Common/GSDevice.h"
#include "pcsx2/GS/GSPerfMon.h"
#include "pcsx2/GSDumpReplayer.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiFullscreen.h"
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/PerformanceMetrics.h"
#include "pcsx2/VMManager.h"
#include "pcsx2/R3000A.h"
#include "pcsx2/IopHw.h"
#include "pcsx2/SPU2/spu2.h"
#include "pcsx2/SPU2/defs.h"

#include "svnrev.h"

// Down here because X11 has a lot of defines that can conflict
#if defined(__linux__) && !defined(__ANDROID__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <sys/select.h>
#include <unistd.h>
#elif defined(__ANDROID__)
#include <sys/select.h>
#include <unistd.h>
#endif

namespace GSRunner
{
	static void InitializeConsole();
	static bool InitializeConfig();
	static void SettingsOverride();
	static bool ParseCommandLineArgs(int argc, char* argv[], VMBootParameters& params);
	static void DumpStats();

	static bool CreatePlatformWindow();
	static void DestroyPlatformWindow();
	static std::optional<WindowInfo> GetPlatformWindowInfo();
	static void PumpPlatformMessages(bool forever = false);
	static void StopPlatformMessagePump();
} // namespace GSRunner

static constexpr u32 WINDOW_WIDTH = 1280;
static constexpr u32 WINDOW_HEIGHT = 960;
// PS2XGS_WINDOW=WxH (e.g. 1280x720 for showcase recordings): start size of the X11 window
static u32 ps2xFensterMass(bool hoehe)
{
	static const std::pair<u32, u32> m = [] { unsigned w = 0, h = 0; const char* e = std::getenv("PS2XGS_WINDOW");
		if (e && std::sscanf(e, "%ux%u", &w, &h) == 2 && w >= 320 && h >= 240) return std::make_pair(static_cast<u32>(w), static_cast<u32>(h)); return std::make_pair(WINDOW_WIDTH, WINDOW_HEIGHT); }();
	return hoehe ? m.second : m.first;
}

static MemorySettingsInterface s_settings_interface;

static std::string s_output_prefix;
static s32 s_loop_count = 1;
static std::optional<bool> s_use_window;
static bool s_no_console = false;

// Owned by the GS thread.
static u32 s_dump_frame_number = 0;
static u32 s_loop_number = s_loop_count;
static double s_last_internal_draws = 0;
static double s_last_draws = 0;
static double s_last_render_passes = 0;
static double s_last_barriers = 0;
static double s_last_copies = 0;
static double s_last_uploads = 0;
static double s_last_readbacks = 0;
static double s_last_depth_copies_rov = 0;
static double s_last_draws_rov = 0;
static double s_last_barriers_rov = 0;
static u64 s_total_internal_draws = 0;
static u64 s_total_draws = 0;
static u64 s_total_render_passes = 0;
static u64 s_total_barriers = 0;
static u64 s_total_copies = 0;
static u64 s_total_uploads = 0;
static u64 s_total_readbacks = 0;
static u64 s_total_copies_rov = 0;
static u64 s_total_draws_rov = 0;
static u64 s_total_barriers_rov = 0;
static u32 s_total_frames = 0;
static u32 s_total_drawn_frames = 0;

static bool s_perf_enable = false;
static float s_perf_updates = 0.0f;
static float s_perf_sum_fps = 0.0f;
static float s_perf_sum_internal_fps = 0.0f;
static float s_perf_sum_cpu_thread_usage = 0.0f;
static float s_perf_sum_cpu_thread_time = 0.0f;
static float s_perf_sum_gs_thread_usage = 0.0f;
static float s_perf_sum_gs_thread_time = 0.0f;
static float s_perf_sum_gpu_time = 0.0f;
static float s_perf_sum_gpu_usage = 0.0f;

bool GSRunner::InitializeConfig()
{
	EmuFolders::SetAppRoot();
	// ps2x: resources (shaders, fonts, GameDB) sit next to the library, not next to the game executable
	if (const char* root = std::getenv("PS2XGS_APPROOT"); root && *root)
		EmuFolders::AppRoot = root;
#if defined(__ANDROID__)
	// PCSX2 only creates the last folder level of the data root; on a fresh install XDG_CONFIG_HOME itself is missing
	if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x)
		FileSystem::CreateDirectoryPath(Path::Combine(x, "PCSX2").c_str(), true);
#endif
	if (!EmuFolders::SetResourcesDirectory() || !EmuFolders::SetDataDirectory(nullptr))
	{
		Console.ErrorFmt("ps2xgs: folders failed (resources '{}', data '{}')", EmuFolders::Resources, EmuFolders::DataRoot);
		return false;
	}
#ifdef _WIN32
	// Own data directory instead of Documents\PCSX2: otherwise an installed PCSX2 shares its shader cache,
	// settings and resources with the port (different format, different version). PS2XGS_DATAROOT overrides it.
	{
		std::string dr;
		if (const char* e = std::getenv("PS2XGS_DATAROOT"); e && *e) dr = e;
		else if (const char* a = std::getenv("APPDATA"); a && *a)
		{
			const char* cn = std::getenv("PS2XGS_CFGNAME");
			dr = std::string(a) + "\\" + ((cn && *cn) ? cn : "ts2-recomp") + "\\pcsx2";
		}
		if (!dr.empty() && FileSystem::CreateDirectoryPath(dr.c_str(), false))
			EmuFolders::DataRoot = dr;
	}
#endif

	CrashHandler::SetWriteDirectory(EmuFolders::DataRoot);

	const char* error;
#if defined(PS2X_ARMSX2)
	// ARMSX2 is built for 16 KB pages and refuses 4 KB kernels (most phones today, the emulator). The bridge only runs the
	// GS: no fastmem/vtlb page protection, and 16 KB rounded allocations are valid on 4 KB pages, so only larger pages fail.
	if (HostSys::GetRuntimePageSize() > __pagesize)
	{
		Console.ErrorFmt("ps2xgs: page size {} > {}", HostSys::GetRuntimePageSize(), __pagesize);
		return false;
	}
#else
	if (!VMManager::PerformEarlyHardwareChecks(&error))
	{
		Console.ErrorFmt("ps2xgs: hardware check failed: {}", error ? error : "?");
		return false;
	}
#endif

#if defined(PS2X_ARMSX2)   // Android build on ARMSX2's PCSX2 (older font API: path + range)
	ImGuiManager::SetFontPathAndRange(EmuFolders::GetOverridableResourcePath("fonts" FS_OSPATH_SEPARATOR_STR "Roboto-Regular.ttf"), {});
#else
	{
		const std::string roboto_path =
			EmuFolders::GetOverridableResourcePath("fonts" FS_OSPATH_SEPARATOR_STR "Roboto-Regular.ttf");
		const auto roboto_data = FileSystem::MapBinaryFileForRead(roboto_path.c_str());
		if (roboto_data.empty())
		{
			Console.ErrorFmt("Failed to load font file '{}'.", roboto_path);
			return false;
		}

		std::vector<ImGuiManager::FontInfo> fonts;
		ImGuiManager::FontInfo fi{};
		fi.data = roboto_data;
		fi.exclude_ranges = {};
		fi.face_name = nullptr;
		fi.is_emoji_font = false;
		fonts.push_back(fi);

		ImGuiManager::SetFonts(std::move(fonts));
	}
#endif

	// don't provide an ini path, or bother loading. we'll store everything in memory.
	MemorySettingsInterface& si = s_settings_interface;
	Host::Internal::SetBaseSettingsLayer(&si);

	VMManager::SetDefaultSettings(si, true, true, true, true, true);

	VMManager::Internal::LoadStartupSettings();
	return true;
}

void Host::CommitBaseSettingChanges()
{
	// nothing to save, we're all in memory
}

void Host::LoadSettings(SettingsInterface& si, std::unique_lock<std::mutex>& lock)
{
}

void Host::CheckForSettingsChanges(const Pcsx2Config& old_config)
{
}

bool Host::RequestResetSettings(bool folders, bool core, bool controllers, bool hotkeys, bool ui)
{
	// not running any UI, so no settings requests will come in
	return false;
}

void Host::SetDefaultUISettings(SettingsInterface& si)
{
	// nothing
}

bool Host::LocaleCircleConfirm()
{
	// not running any UI, so no settings requests will come in
	return false;
}

std::unique_ptr<ProgressCallback> Host::CreateHostProgressCallback()
{
	return ProgressCallback::CreateNullProgressCallback();
}

void Host::ReportInfoAsync(const std::string_view title, const std::string_view message)
{
	if (!title.empty() && !message.empty())
		INFO_LOG("ReportInfoAsync: {}: {}", title, message);
	else if (!message.empty())
		INFO_LOG("ReportInfoAsync: {}", message);
}

void Host::ReportErrorAsync(const std::string_view title, const std::string_view message)
{
	if (!title.empty() && !message.empty())
		ERROR_LOG("ReportErrorAsync: {}: {}", title, message);
	else if (!message.empty())
		ERROR_LOG("ReportErrorAsync: {}", message);
}

void Host::OpenURL(const std::string_view url)
{
	// noop
}

bool Host::CopyTextToClipboard(const std::string_view text)
{
	return false;
}

#if !defined(PS2X_ARMSX2)
std::string Host::GetTextFromClipboard()
{
	return std::string();
}
#endif

void Host::BeginTextInput()
{
	// noop
}

void Host::EndTextInput()
{
	// noop
}

std::optional<WindowInfo> Host::GetTopLevelWindowInfo()
{
	return GSRunner::GetPlatformWindowInfo();
}

void Host::OnInputDeviceConnected(const std::string_view identifier, const std::string_view device_name)
{
}

void Host::OnInputDeviceDisconnected(const InputBindingKey key, const std::string_view identifier)
{
}

void Host::SetMouseMode(bool relative_mode, bool hide_cursor)
{
}

#if !defined(PS2X_ARMSX2)
void Host::SetMouseLock(bool state)
{
}
#endif

std::optional<WindowInfo> Host::AcquireRenderWindow(bool recreate_window)
{
	return GSRunner::GetPlatformWindowInfo();
}

void Host::ReleaseRenderWindow()
{
}

void Host::BeginPresentFrame()
{
	if (s_loop_number == 0 && !s_output_prefix.empty())
	{
		// when we wrap around, don't race other files
		GSJoinSnapshotThreads();

		// queue dumping of this frame
		std::string dump_path(fmt::format("{}_frame{:05}.png", s_output_prefix, s_dump_frame_number));
		GSQueueSnapshot(dump_path);
	}

	if (GSIsHardwareRenderer())
	{
		const u32 last_draws = s_total_internal_draws;
		const u32 last_uploads = s_total_uploads;

		static constexpr auto update_stat = [](GSPerfMon::counter_t counter, u64& dst, double& last) {
			// perfmon resets every 30 frames to zero
			const double val = g_perfmon.GetCounter(counter);
			dst += static_cast<u64>((val < last) ? val : (val - last));
			last = val;
		};

		update_stat(GSPerfMon::Draw, s_total_internal_draws, s_last_internal_draws);
		update_stat(GSPerfMon::DrawCalls, s_total_draws, s_last_draws);
		update_stat(GSPerfMon::RenderPasses, s_total_render_passes, s_last_render_passes);
		update_stat(GSPerfMon::Barriers, s_total_barriers, s_last_barriers);
		update_stat(GSPerfMon::TextureCopies, s_total_copies, s_last_copies);
		update_stat(GSPerfMon::TextureUploads, s_total_uploads, s_last_uploads);
		update_stat(GSPerfMon::Readbacks, s_total_readbacks, s_last_readbacks);
#if !defined(PS2X_ARMSX2)
		update_stat(GSPerfMon::TextureCopiesROV, s_total_copies_rov, s_last_depth_copies_rov);
		update_stat(GSPerfMon::DrawCallsROV, s_total_draws_rov, s_last_draws_rov);
		update_stat(GSPerfMon::BarriersROV, s_total_barriers_rov, s_last_barriers_rov);
#endif

		const bool idle_frame = s_total_frames && (last_draws == s_total_internal_draws && last_uploads == s_total_uploads);

		if (!idle_frame)
			s_total_drawn_frames++;

		s_total_frames++;

		// PS2XGS_STAT=1: print the PCSX2 counters every 50 frames (draws, render passes, barriers, copies, uploads, readbacks)
		static const bool statOn = [] { const char* e = std::getenv("PS2XGS_STAT"); return e && *e == '1'; }();
		if (statOn && (s_total_frames % 50) == 0)
			Console.WriteLn("[ps2xgs-stat] frames=%llu draws=%llu calls=%llu passes=%llu barriers=%llu copies=%llu uploads=%llu readbacks=%llu",
				(unsigned long long)s_total_frames, (unsigned long long)s_total_internal_draws, (unsigned long long)s_total_draws,
				(unsigned long long)s_total_render_passes, (unsigned long long)s_total_barriers, (unsigned long long)s_total_copies,
				(unsigned long long)s_total_uploads, (unsigned long long)s_total_readbacks);

		std::atomic_thread_fence(std::memory_order_release);
	}
}

void Host::RequestResizeHostDisplay(s32 width, s32 height)
{
}

void Host::OnVMStarting()
{
}

void Host::OnVMStarted()
{
}

void Host::OnVMDestroyed()
{
}

void Host::OnVMPaused()
{
}

void Host::OnVMResumed()
{
}

void Host::OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
	const std::string& disc_serial, u32 disc_crc, u32 current_crc)
{
}

// forward declarations (input state is defined further down; the menu cursor in ps2xmenu::draw reads it)
namespace ps2xin
{
	extern std::atomic<long long> menuZeigerMs;
	extern std::atomic<bool> mausGefangen;
	extern std::atomic<long long> padAktivMs;
	extern std::atomic<int> mausDX, mausDY;
	long long jetztMs();
	bool menuMausAn();
}

namespace ps2xmenu { void autoWaechter(float vps); }
void Host::OnPerformanceMetricsUpdated()
{
	ps2xmenu::autoWaechter(PerformanceMetrics::GetFPS());
	// PS2XGS_PERFLOG=1: log the real game frame rate (as in the FPS display) and VBlanks/s
	static const bool perflog = std::getenv("PS2XGS_PERFLOG") != nullptr;
	if (perflog)
		Console.WriteLn(fmt::format("[ps2xperf] FPS {:.2f} ({}) | VPS {:.2f} | Bildzeit {:.2f} ms | max {:.2f} ms", PerformanceMetrics::GetInternalFPS(),
			PerformanceMetrics::GetInternalFPSMethod() == PerformanceMetrics::InternalFPSMethod::GSPrivilegedRegister ? "P" :
			PerformanceMetrics::GetInternalFPSMethod() == PerformanceMetrics::InternalFPSMethod::DISPFBBlit ? "B" : "-",
			PerformanceMetrics::GetFPS(), PerformanceMetrics::GetAverageFrameTime(), PerformanceMetrics::GetMaximumFrameTime()));   // max = worst frame of the interval (stutter)
	if (s_perf_enable)
	{
		s_perf_updates += 1.0f;
		s_perf_sum_fps += PerformanceMetrics::GetFPS();
		s_perf_sum_internal_fps += PerformanceMetrics::GetInternalFPS();
		s_perf_sum_cpu_thread_usage += PerformanceMetrics::GetCPUThreadUsage();
		s_perf_sum_cpu_thread_time += PerformanceMetrics::GetCPUThreadAverageTime();
		s_perf_sum_gs_thread_usage += PerformanceMetrics::GetGSThreadUsage();
		s_perf_sum_gs_thread_time += PerformanceMetrics::GetGSThreadAverageTime();
		s_perf_sum_gpu_time += PerformanceMetrics::GetGPUAverageTime();
		s_perf_sum_gpu_usage += PerformanceMetrics::GetGPUUsage();
	}
}

void Host::OnSaveStateLoading(const std::string_view filename)
{
}

void Host::OnSaveStateLoaded(const std::string_view filename, bool was_successful)
{
}

void Host::OnSaveStateSaved(const std::string_view filename)
{
}

void Host::RunOnCPUThread(std::function<void()> function, bool block /* = false */)
{
	pxFailRel("Not implemented");
}

void Host::RefreshGameListAsync(bool invalidate_cache)
{
}

void Host::CancelGameListRefresh()
{
}

bool Host::IsFullscreen()
{
	return false;
}

void Host::SetFullscreen(bool enabled)
{
}

void Host::OnCaptureStarted(const std::string& filename)
{
}

void Host::OnCaptureStopped()
{
}

void Host::RequestExitApplication(bool allow_confirm)
{
}

void Host::RequestExitBigPicture()
{
}

void Host::RequestVMShutdown(bool allow_confirm, bool allow_save_state, bool default_save_state)
{
	VMManager::SetState(VMState::Stopping);
}

void Host::OnAchievementsLoginSuccess(const char* username, u32 points, u32 sc_points, u32 unread_messages)
{
	// noop
}

void Host::OnAchievementsLoginRequested(Achievements::LoginRequestReason reason)
{
	// noop
}

void Host::OnAchievementsHardcoreModeChanged(bool enabled)
{
	// noop
}

void Host::OnAchievementsRefreshed()
{
	// noop
}

bool Host::InBatchMode()
{
	return false;
}

bool Host::InNoGUIMode()
{
	return false;
}

bool Host::ShouldPreferHostFileSelector()
{
	return false;
}

void Host::OpenHostFileSelectorAsync(std::string_view title, bool select_directory, FileSelectorCallback callback,
	FileSelectorFilters filters, std::string_view initial_directory)
{
	callback(std::string());
}

#if !defined(PS2X_ARMSX2)
int Host::LocaleSensitiveCompare(std::string_view lhs, std::string_view rhs)
{
	const int res = std::strncmp(lhs.data(), rhs.data(), std::min(lhs.size(), rhs.size()));
	if (res != 0)
		return res;
	return lhs.size() > rhs.size() ? 1 : (lhs.size() < rhs.size() ? -1 : 0);
}
#endif

std::optional<u32> InputManager::ConvertHostKeyboardStringToCode(const std::string_view str)
{
	return std::nullopt;
}

std::optional<std::string> InputManager::ConvertHostKeyboardCodeToString(u32 code)
{
	return std::nullopt;
}

const char* InputManager::ConvertHostKeyboardCodeToIcon(u32 code)
{
	return nullptr;
}

BEGIN_HOTKEY_LIST(g_host_hotkeys)
END_HOTKEY_LIST()

static void PrintCommandLineVersion()
{
	std::fprintf(stderr, "PCSX2 GS Runner Version %s\n", GIT_REV);
	std::fprintf(stderr, "https://pcsx2.net/\n");
	std::fprintf(stderr, "\n");
}

static void PrintCommandLineHelp(const char* progname)
{
	PrintCommandLineVersion();
	std::fprintf(stderr, "Usage: %s [parameters] [--] [filename]\n", progname);
	std::fprintf(stderr, "\n");
	std::fprintf(stderr, "  -help: Displays this information and exits.\n");
	std::fprintf(stderr, "  -version: Displays version information and exits.\n");
	std::fprintf(stderr, "  -dumpdir <dir>: Frame dump directory (will be dumped as filename_frameN.png).\n");
	std::fprintf(stderr, "  -dump [rt|tex|z|f|a|i|tr|ds|fs|hw]: Enabling dumping of render target, texture, z buffer, frame, "
		"alphas, and info (context, vertices, list of transfers), transfers images, draw stats, frame stats, HW config, respectively, per draw. Generates lots of data.\n");
	std::fprintf(stderr, "  -dumprange N[,L,B]: Start dumping from draw N (base 0), stops after L draws, and only "
		"those draws that are multiples of B (intersection of -dumprange and -dumprangef used)."
		"Defaults to 0,-1,1 (all draws). Only used if -dump used.\n");
	std::fprintf(stderr, "  -dumprangef NF[,LF,BF]: Start dumping from frame NF (base 0), stops after LF frames, "
		"and only those frames that are multiples of BF (intersection of -dumprange and -dumprangef used).\n"
		"Defaults to 0,-1,1 (all frames). Only used if -dump is used.\n");
	std::fprintf(stderr, "  -loop <count>: Loops dump playback N times. Defaults to 1. 0 will loop infinitely.\n");
	std::fprintf(stderr, "  -renderer <renderer>: Sets the graphics renderer. Defaults to Auto.\n");
	std::fprintf(stderr, "  -swthreads <threads>: Sets the number of threads for the software renderer.\n");
	std::fprintf(stderr, "  -window: Forces a window to be displayed.\n");
	std::fprintf(stderr, "  -surfaceless: Disables showing a window.\n");
	std::fprintf(stderr, "  -logfile <filename>: Writes emu log to filename.\n");
	std::fprintf(stderr, "  -noshadercache: Disables the shader cache (useful for parallel runs).\n");
	std::fprintf(stderr, "  -perf: Enable frame timing performance stats.\n");
	std::fprintf(stderr, "  --: Signals that no more arguments will follow and the remaining\n"
						 "    parameters make up the filename. Use when the filename contains\n"
						 "    spaces or starts with a dash.\n");
	std::fprintf(stderr, "\n");
}

void GSRunner::InitializeConsole()
{
	const char* var = std::getenv("PCSX2_NOCONSOLE");
	s_no_console = (var && StringUtil::FromChars<bool>(var).value_or(false));
	if (!s_no_console)
		Log::SetConsoleOutputLevel(LOGLEVEL_DEBUG);
}

bool GSRunner::ParseCommandLineArgs(int argc, char* argv[], VMBootParameters& params)
{
	std::string dumpdir; // Save from argument -dumpdir for creating sub-directories
	bool no_more_args = false;
	for (int i = 1; i < argc; i++)
	{
		if (!no_more_args)
		{
#define CHECK_ARG(str) !std::strcmp(argv[i], str)
#define CHECK_ARG_PARAM(str) (!std::strcmp(argv[i], str) && ((i + 1) < argc))

			if (CHECK_ARG("-help"))
			{
				PrintCommandLineHelp(argv[0]);
				return false;
			}
			else if (CHECK_ARG("-version"))
			{
				PrintCommandLineVersion();
				return false;
			}
			else if (CHECK_ARG_PARAM("-dumpdir"))
			{
				dumpdir = s_output_prefix = StringUtil::StripWhitespace(argv[++i]);
				if (s_output_prefix.empty())
				{
					Console.Error("Invalid dump directory specified.");
					return false;
				}

				if (!FileSystem::DirectoryExists(s_output_prefix.c_str()) && !FileSystem::CreateDirectoryPath(s_output_prefix.c_str(), false))
				{
					Console.Error("Failed to create output directory");
					return false;
				}

				continue;
			}
			else if (CHECK_ARG_PARAM("-dump"))
			{
				std::string str(argv[++i]);

				s_settings_interface.SetBoolValue("EmuCore/GS", "DumpGSData", true);

				if (str.find("rt") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveRT", true);
				if (str.find("f") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveFrame", true);
				if (str.find("tex") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveTexture", true);
				if (str.find("z") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveDepth", true);
				if (str.find("a") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveAlpha", true);
				if (str.find("i") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveInfo", true);
				if (str.find("tr") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveTransferImages", true);
				if (str.find("ds") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveDrawStats", true);
				if (str.find("fs") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveFrameStats", true);
				if (str.find("hw") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "SaveHWConfig", true);
				continue;
			}
			else if (CHECK_ARG_PARAM("-dumprange"))
			{
				std::string str(argv[++i]);

				std::vector<std::string_view> split = StringUtil::SplitString(str, ',');
				int start = 0;
				int num = -1;
				int by = 1;
				if (split.size() > 0)
				{
					start = StringUtil::FromChars<int>(split[0]).value_or(0);
				}
				if (split.size() > 1)
				{
					num = StringUtil::FromChars<int>(split[1]).value_or(-1);
				}
				if (split.size() > 2)
				{
					by = std::max(1, StringUtil::FromChars<int>(split[2]).value_or(1));
				}
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveDrawStart", start);
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveDrawCount", num);
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveDrawBy", by);
				continue;
			}
			else if (CHECK_ARG_PARAM("-dumprangef"))
			{
				std::string str(argv[++i]);

				std::vector<std::string_view> split = StringUtil::SplitString(str, ',');
				int start = 0;
				int num = -1;
				int by = 1;
				if (split.size() > 0)
				{
					start = StringUtil::FromChars<int>(split[0]).value_or(0);
				}
				if (split.size() > 1)
				{
					num = StringUtil::FromChars<int>(split[1]).value_or(-1);
				}
				if (split.size() > 2)
				{
					by = std::max(1, StringUtil::FromChars<int>(split[2]).value_or(1));
				}
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveFrameStart", start);
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveFrameCount", num);
				s_settings_interface.SetIntValue("EmuCore/GS", "SaveFrameBy", by);
				continue;
			}
			else if (CHECK_ARG_PARAM("-dumpdirhw"))
			{
				s_settings_interface.SetStringValue("EmuCore/GS", "HWDumpDirectory", argv[++i]);
				continue;
			}
			else if (CHECK_ARG_PARAM("-dumpdirsw"))
			{
				s_settings_interface.SetStringValue("EmuCore/GS", "SWDumpDirectory", argv[++i]);
				continue;
			}
			else if (CHECK_ARG_PARAM("-loop"))
			{
				s_loop_count = StringUtil::FromChars<s32>(argv[++i]).value_or(0);
				Console.WriteLn("Looping dump playback %d times.", s_loop_count);
				continue;
			}
			else if (CHECK_ARG_PARAM("-renderer"))
			{
				const char* rname = argv[++i];

				GSRendererType type = GSRendererType::Auto;
				if (StringUtil::Strcasecmp(rname, "Auto") == 0)
					type = GSRendererType::Auto;
#ifdef _WIN32
				else if (StringUtil::Strcasecmp(rname, "dx11") == 0)
					type = GSRendererType::DX11;
				else if (StringUtil::Strcasecmp(rname, "dx12") == 0)
					type = GSRendererType::DX12;
#endif
#ifdef ENABLE_OPENGL
				else if (StringUtil::Strcasecmp(rname, "gl") == 0)
					type = GSRendererType::OGL;
#endif
#ifdef ENABLE_VULKAN
				else if (StringUtil::Strcasecmp(rname, "vulkan") == 0)
					type = GSRendererType::VK;
#endif
#ifdef __APPLE__
				else if (StringUtil::Strcasecmp(rname, "metal") == 0)
					type = GSRendererType::Metal;
#endif
				else if (StringUtil::Strcasecmp(rname, "sw") == 0)
					type = GSRendererType::SW;
				else
				{
					Console.Error("Unknown renderer '%s'", rname);
					return false;
				}

				Console.WriteLn("Using %s renderer.", Pcsx2Config::GSOptions::GetRendererName(type));
				s_settings_interface.SetIntValue("EmuCore/GS", "Renderer", static_cast<int>(type));
				continue;
			}
			else if (CHECK_ARG_PARAM("-swthreads"))
			{
				const int swthreads = StringUtil::FromChars<int>(argv[++i]).value_or(0);
				if (swthreads < 0)
				{
					Console.WriteLn("Invalid number of software threads");
					return false;
				}
				
				Console.WriteLn(fmt::format("Setting number of software threads to {}", swthreads));
				s_settings_interface.SetIntValue("EmuCore/GS", "SWExtraThreads", swthreads);
				continue;
			}
			else if (CHECK_ARG_PARAM("-renderhacks"))
			{
				std::string str(argv[++i]);

				s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks", true);

				if (str.find("af") != std::string::npos)
					s_settings_interface.SetIntValue("EmuCore/GS", "UserHacks_AutoFlushLevel", 1);
				if (str.find("cpufb") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks_CPU_FB_Conversion", true);
				if (str.find("dds") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks_DisableDepthSupport", true);
				if (str.find("dpi") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks_DisablePartialInvalidation", true);
				if (str.find("dsf") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks_Disable_Safe_Features", true);
				if (str.find("tinrt") != std::string::npos)
					s_settings_interface.SetIntValue("EmuCore/GS", "UserHacks_TextureInsideRt", 1);
				if (str.find("plf") != std::string::npos)
					s_settings_interface.SetBoolValue("EmuCore/GS", "preload_frame_with_gs_data", true);

				continue;
			}
			else if (CHECK_ARG_PARAM("-ini"))
			{
				std::string path = std::string(StringUtil::StripWhitespace(argv[++i]));
				if (!FileSystem::FileExists(path.c_str()))
				{
					Console.ErrorFmt("INI file {} does not exit.", path);
					return false;
				}

				INISettingsInterface si_ini(path);

				if (!si_ini.Load())
				{
					Console.ErrorFmt("Unable to load INI settings from {}.", path);
					return false;
				}

				for (const auto& [key, value] : si_ini.GetKeyValueList("EmuCore/GS"))
					s_settings_interface.SetStringValue("EmuCore/GS", key.c_str(), value.c_str());

				continue;
			}
			else if (CHECK_ARG_PARAM("-upscale"))
			{
				const float upscale = StringUtil::FromChars<float>(argv[++i]).value_or(0.0f);
				if (upscale < 0.5f)
				{
					Console.WriteLn("Invalid upscale multiplier");
					return false;
				}

				Console.WriteLn(fmt::format("Setting upscale multiplier to {}", upscale));
				s_settings_interface.SetFloatValue("EmuCore/GS", "upscale_multiplier", upscale);
				continue;
			}
			else if (CHECK_ARG_PARAM("-logfile"))
			{
				const char* logfile = argv[++i];
				if (std::strlen(logfile) > 0)
				{
					// disable timestamps, since we want to be able to diff the logs
					Console.WriteLn("Logging to %s...", logfile);
					VMManager::Internal::SetFileLogPath(logfile);
					s_settings_interface.SetBoolValue("Logging", "EnableFileLogging", true);
					s_settings_interface.SetBoolValue("Logging", "EnableTimestamps", false);
				}

				continue;
			}
			else if (CHECK_ARG("-noshadercache"))
			{
				Console.WriteLn("Disabling shader cache");
				s_settings_interface.SetBoolValue("EmuCore/GS", "DisableShaderCache", true);
				continue;
			}
			else if (CHECK_ARG("-window"))
			{
				Console.WriteLn("Creating window");
				s_use_window = true;
				continue;
			}
			else if (CHECK_ARG("-surfaceless"))
			{
				Console.WriteLn("Running surfaceless");
				s_use_window = false;
				continue;
			}
			else if (CHECK_ARG("-perf"))
			{
				Console.WriteLn("Enable performance stats");
				s_perf_enable = true;
				continue;
			}
			else if (CHECK_ARG("-debugdevice"))
			{
				Console.WriteLn("Enable debug device");
				s_settings_interface.SetBoolValue("EmuCore/GS", "UseDebugDevice", true);
				continue;
			}
			else if (CHECK_ARG("--"))
			{
				no_more_args = true;
				continue;
			}
			else if (argv[i][0] == '-')
			{
				Console.Error("Unknown parameter: '%s'", argv[i]);
				return false;
			}

#undef CHECK_ARG
#undef CHECK_ARG_PARAM
		}

		if (!params.filename.empty())
			params.filename += ' ';
		params.filename += argv[i];
	}

	if (params.filename.empty())
	{
		Console.Error("No dump filename provided.");
		return false;
	}

	if (!VMManager::IsGSDumpFileName(params.filename))
	{
		Console.Error("Provided filename is not a GS dump.");
		return false;
	}

	if (s_settings_interface.GetBoolValue("EmuCore/GS", "DumpGSData") && !dumpdir.empty())
	{
		if (s_settings_interface.GetStringValue("EmuCore/GS", "HWDumpDirectory").empty())
			s_settings_interface.SetStringValue("EmuCore/GS", "HWDumpDirectory", dumpdir.c_str());
		if (s_settings_interface.GetStringValue("EmuCore/GS", "SWDumpDirectory").empty())
			s_settings_interface.SetStringValue("EmuCore/GS", "SWDumpDirectory", dumpdir.c_str());
		
		// Disable saving frames with SaveSnapshotToMemory()
		// Instead we save more "raw" snapshots when using -dump.
		s_output_prefix = "";
	}

	// set up the frame dump directory
	if (!s_output_prefix.empty())
	{
		// strip off all extensions
		std::string_view title(Path::GetFileTitle(params.filename));
		if (StringUtil::EndsWithNoCase(title, ".gs"))
			title = Path::GetFileTitle(title);

		s_output_prefix = Path::Combine(s_output_prefix, StringUtil::StripWhitespace(title));
		Console.WriteLn(fmt::format("Saving dumps as {}_frameN.png", s_output_prefix));
	}

	return true;
}

void GSRunner::SettingsOverride()
{
	// complete as quickly as possible
	s_settings_interface.SetBoolValue("EmuCore/GS", "FrameLimitEnable", false);
	s_settings_interface.SetIntValue("EmuCore/GS", "VsyncEnable", false);

	// Force screenshot quality settings to something more performant, overriding any defaults good for users.
	s_settings_interface.SetIntValue("EmuCore/GS", "ScreenshotFormat", static_cast<int>(GSScreenshotFormat::PNG));
	s_settings_interface.SetIntValue("EmuCore/GS", "ScreenshotQuality", 10);

	// ensure all input sources are disabled, we're not using them
	s_settings_interface.SetBoolValue("InputSources", "SDL", false);
	s_settings_interface.SetBoolValue("InputSources", "XInput", false);

	// we don't need any sound output
	s_settings_interface.SetStringValue("SPU2/Output", "OutputModule", "nullout");
	s_settings_interface.SetStringValue("SPU2/Output", "Backend", "Null"); // sound only in the real game (ps2xgs_start)

	// none of the bindings are going to resolve to anything
	Pad::ClearPortBindings(s_settings_interface, 0);
	s_settings_interface.ClearSection("Hotkeys");

	// force logging
	s_settings_interface.SetBoolValue("Logging", "EnableSystemConsole", !s_no_console);
	s_settings_interface.SetBoolValue("Logging", "EnableTimestamps", true);
	s_settings_interface.SetBoolValue("Logging", "EnableVerbose", true);

	// nothing of PCSX2's own on-screen display in the picture (FPS/resolution only when switched on in the menu, F9)
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowFPS", false);
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowResolution", false);
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowGSStats", false);
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowSettings", false);
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowInputs", false);

	// remove memory cards, so we don't have sharing violations
	for (u32 i = 0; i < 2; i++)
	{
		s_settings_interface.SetBoolValue("MemoryCards", fmt::format("Slot{}_Enable", i + 1).c_str(), false);
		s_settings_interface.SetStringValue("MemoryCards", fmt::format("Slot{}_Filename", i + 1).c_str(), "");
	}
}

void GSRunner::DumpStats()
{
	std::atomic_thread_fence(std::memory_order_acquire);
	Console.WriteLn(fmt::format("======= HW STATISTICS FOR {} ({}) FRAMES ========", s_total_frames, s_total_drawn_frames));
	Console.WriteLn(fmt::format("@HWSTAT@ Draw Calls: {} (avg {})", s_total_draws, static_cast<u64>(std::ceil(s_total_draws / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Render Passes: {} (avg {})", s_total_render_passes, static_cast<u64>(std::ceil(s_total_render_passes / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Barriers: {} (avg {})", s_total_barriers, static_cast<u64>(std::ceil(s_total_barriers / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Copies: {} (avg {})", s_total_copies, static_cast<u64>(std::ceil(s_total_copies / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Uploads: {} (avg {})", s_total_uploads, static_cast<u64>(std::ceil(s_total_uploads / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Readbacks: {} (avg {})", s_total_readbacks, static_cast<u64>(std::ceil(s_total_readbacks / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Copies (ROV): {} (avg {})", s_total_copies_rov, static_cast<u64>(std::ceil(s_total_copies_rov / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Draws Calls (ROV): {} (avg {})", s_total_draws_rov, static_cast<u64>(std::ceil(s_total_draws_rov / static_cast<double>(s_total_drawn_frames)))));
	Console.WriteLn(fmt::format("@HWSTAT@ Barriers (ROV): {} (avg {})", s_total_barriers_rov, static_cast<u64>(std::ceil(s_total_barriers_rov / static_cast<double>(s_total_drawn_frames)))));
	if (s_perf_enable)
	{
		Console.WriteLn(fmt::format("@HWSTAT@ Minimum Frame Time: {:.3f} ms ({:.3f} FPS)", PerformanceMetrics::GetMinimumFrameTime(), 1000.0f / PerformanceMetrics::GetMinimumFrameTime()));
		Console.WriteLn(fmt::format("@HWSTAT@ Average Frame Time: {:.3f} ms ({:.3f} FPS)", PerformanceMetrics::GetAverageFrameTime(), 1000.0f / PerformanceMetrics::GetAverageFrameTime()));
		Console.WriteLn(fmt::format("@HWSTAT@ Maximum Frame Time: {:.3f} ms ({:.3f} FPS)", PerformanceMetrics::GetMaximumFrameTime(), 1000.0f / PerformanceMetrics::GetMaximumFrameTime()));
		Console.WriteLn(fmt::format("@HWSTAT@ CPU Thread Usage: {:.3f} %", s_perf_sum_cpu_thread_usage / s_perf_updates));
		Console.WriteLn(fmt::format("@HWSTAT@ GS Thread Usage: {:.3f} %", s_perf_sum_gs_thread_usage / s_perf_updates));
		Console.WriteLn(fmt::format("@HWSTAT@ GPU Usage: {:.3f} %", s_perf_sum_gpu_usage / s_perf_updates));
		Console.WriteLn(fmt::format("@HWSTAT@ Average CPU Thread Time: {:.3f} ms", s_perf_sum_cpu_thread_time / s_perf_updates));
		Console.WriteLn(fmt::format("@HWSTAT@ Average GS Thread Time: {:.3f} ms", s_perf_sum_gs_thread_time / s_perf_updates));
		Console.WriteLn(fmt::format("@HWSTAT@ Average GPU Time: {:.3f} ms", s_perf_sum_gpu_time / s_perf_updates));
	}
	Console.WriteLn("============================================");
}

#ifdef _WIN32
// We can't handle unicode in filenames if we don't use wmain on Win32.
#define main real_main
#endif

static void CPUThreadMain(VMBootParameters* params, std::atomic<int>* ret)
{
	ret->store(EXIT_FAILURE);

	if (VMManager::Internal::CPUThreadInitialize())
	{
		// apply new settings (e.g. pick up renderer change)
		VMManager::ApplySettings();
		GSDumpReplayer::SetIsDumpRunner(true);

#if defined(PS2X_ARMSX2)
		if (VMManager::Initialize(*params))
#else
		if (VMManager::Initialize(*params) == VMBootResult::StartupSuccess)
#endif
		{
			// run until end
			GSDumpReplayer::SetLoopCount(s_loop_count);
			VMManager::SetState(VMState::Running);
			if (s_perf_enable)
			{
				VMManager::SetLimiterMode(LimiterModeType::Unlimited);
				g_gs_device->SetGPUTimingEnabled(true);
			}
			while (VMManager::GetState() == VMState::Running)
				VMManager::Execute();
			VMManager::Shutdown(false);
			GSRunner::DumpStats();
			ret->store(EXIT_SUCCESS);
		}
	}

	VMManager::Internal::CPUThreadShutdown();
	GSRunner::StopPlatformMessagePump();
}

void Host::PumpMessagesOnCPUThread()
{
	// update GS thread copy of frame number
	MTGS::RunOnGSThread([frame_number = GSDumpReplayer::GetFrameNumber()]() { s_dump_frame_number = frame_number; });
	MTGS::RunOnGSThread([loop_number = GSDumpReplayer::GetLoopCount()]() { s_loop_number = loop_number; });
}

s32 Host::Internal::GetTranslatedStringImpl(
	const std::string_view context, const std::string_view msg, char* tbuf, size_t tbuf_space)
{
	if (msg.size() > tbuf_space)
		return -1;
	else if (msg.empty())
		return 0;

	std::memcpy(tbuf, msg.data(), msg.size());
	return static_cast<s32>(msg.size());
}

std::string Host::TranslatePluralToString(const char* context, const char* msg, const char* disambiguation, int count)
{
	TinyString count_str = TinyString::from_format("{}", count);

	std::string ret(msg);
	for (;;)
	{
		std::string::size_type pos = ret.find("%n");
		if (pos == std::string::npos)
			break;

		ret.replace(pos, pos + 2, count_str.view());
	}

	return ret;
}

//////////////////////////////////////////////////////////////////////////
// Platform specific code
//////////////////////////////////////////////////////////////////////////

#if defined(__APPLE__)

static void* s_window;
static WindowInfo s_wi;

bool GSRunner::CreatePlatformWindow()
{
	pxAssertRel(!s_window, "Tried to create window when there already was one!");
	s_window = CocoaTools::CreateWindow("PCSX2 GS Runner", WINDOW_WIDTH, WINDOW_HEIGHT);
	CocoaTools::GetWindowInfoFromWindow(&s_wi, s_window);
	PumpPlatformMessages();
	return s_window;
}

void GSRunner::DestroyPlatformWindow()
{
	if (s_window) {
		CocoaTools::DestroyWindow(s_window);
		s_window = nullptr;
	}
}

std::optional<WindowInfo> GSRunner::GetPlatformWindowInfo()
{
	WindowInfo wi;
	if (s_window)
		wi = s_wi;
	else
		wi.type = WindowInfo::Type::Surfaceless;
	return wi;
}

void GSRunner::PumpPlatformMessages(bool forever)
{
	CocoaTools::RunCocoaEventLoop(forever);
}

void GSRunner::StopPlatformMessagePump()
{
	CocoaTools::StopMainThreadEventLoop();
}

#elif defined(_WIN32) || defined(__linux__)
#ifdef _WIN32
// ps2x Windows: same game menu/input logic as on Linux, window through Win32 (own UI thread)
#include <windowsx.h>
#include <direct.h>
#include <sys/stat.h>
using Display = void;
using Window = HWND;
using KeySym = unsigned long;
#ifndef None
#define None 0
#endif
static Display* s_display = nullptr; // = window exists (points to the HWND)
static void* s_sdlWin = nullptr;   // Linux only (native Wayland window)
static Window s_window = None;
static int ps2x_mkdir(const char* p, int) { return _mkdir(p); }
static int ps2x_setenv(const char* k, const char* v, int ow) { if (!ow && std::getenv(k)) return 0; return _putenv_s(k, v); }
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
// X11 key symbols (same values) so that the shared key logic stays unchanged
enum : KeySym { XK_BackSpace = 0xff08, XK_Tab = 0xff09, XK_Return = 0xff0d, XK_Escape = 0xff1b, XK_Left = 0xff51, XK_Up = 0xff52,
	XK_Right = 0xff53, XK_Down = 0xff54, XK_Print = 0xff61, XK_KP_Enter = 0xff8d, XK_F1 = 0xffbe, XK_F7 = 0xffc4, XK_F8 = 0xffc5, XK_F9 = 0xffc6, XK_F10 = 0xffc7,
	XK_F11 = 0xffc8, XK_F12 = 0xffc9, XK_Shift_L = 0xffe1, XK_Shift_R = 0xffe2, XK_space = 0x20,
	XK_A = 'A', XK_C = 'C', XK_D = 'D', XK_E = 'E', XK_F = 'F', XK_G = 'G', XK_I = 'I', XK_J = 'J', XK_K = 'K', XK_L = 'L', XK_Q = 'Q',
	XK_R = 'R', XK_S = 'S', XK_V = 'V', XK_W = 'W', XK_X = 'X', XK_Y = 'Y', XK_Z = 'Z',
	XK_a = 'a', XK_c = 'c', XK_d = 'd', XK_e = 'e', XK_f = 'f', XK_g = 'g', XK_i = 'i', XK_j = 'j', XK_k = 'k', XK_l = 'l', XK_q = 'q',
	XK_r = 'r', XK_s = 's', XK_v = 'v', XK_w = 'w', XK_x = 'x', XK_y = 'y', XK_z = 'z' };
#elif defined(__ANDROID__)
// ps2x Android (4 Dec 2026): no X11. The window is the ANativeWindow of the runtime's NativeActivity (ps2xgs_android_window);
// the shared menu/input logic stays, keys come as X11 symbol values like on Windows.
#include <sys/stat.h>
#include <android/native_window.h>
using Display = void;
using Window = ANativeWindow*;
using KeySym = unsigned long;
#ifndef None
#define None nullptr
#endif
static Display* s_display = nullptr; // = window exists (points to the ANativeWindow)
static void* s_sdlWin = nullptr;   // Linux only (native Wayland window)
static Window s_window = None;
static int ps2x_mkdir(const char* p, int m) { return mkdir(p, static_cast<mode_t>(m)); }
static int ps2x_setenv(const char* k, const char* v, int ow) { return setenv(k, v, ow); }
enum : KeySym { XK_BackSpace = 0xff08, XK_Tab = 0xff09, XK_Return = 0xff0d, XK_Escape = 0xff1b, XK_Left = 0xff51, XK_Up = 0xff52,
	XK_Right = 0xff53, XK_Down = 0xff54, XK_Print = 0xff61, XK_KP_Enter = 0xff8d, XK_F1 = 0xffbe, XK_F7 = 0xffc4, XK_F8 = 0xffc5, XK_F9 = 0xffc6, XK_F10 = 0xffc7,
	XK_F11 = 0xffc8, XK_F12 = 0xffc9, XK_Shift_L = 0xffe1, XK_Shift_R = 0xffe2, XK_space = 0x20,
	XK_A = 'A', XK_C = 'C', XK_D = 'D', XK_E = 'E', XK_F = 'F', XK_G = 'G', XK_I = 'I', XK_J = 'J', XK_K = 'K', XK_L = 'L', XK_Q = 'Q',
	XK_R = 'R', XK_S = 'S', XK_V = 'V', XK_W = 'W', XK_X = 'X', XK_Y = 'Y', XK_Z = 'Z',
	XK_a = 'a', XK_c = 'c', XK_d = 'd', XK_e = 'e', XK_f = 'f', XK_g = 'g', XK_i = 'i', XK_j = 'j', XK_k = 'k', XK_l = 'l', XK_q = 'q',
	XK_r = 'r', XK_s = 's', XK_v = 'v', XK_w = 'w', XK_x = 'x', XK_y = 'y', XK_z = 'z' };
#else
#include <sys/stat.h>
static Display* s_display = nullptr;
static Window s_window = None;
// 17 Dec 2026 (user: "that is not the right resolution, crooked numbers"; his KDE: 3440x1440 at 125 %, X11 apps at 150 %):
// under XWayland the window got 4128x1728 X pixels and KWin shrank the picture again to 3440x1440 (soft, 44 % extra work).
// On Wayland the window is now a native Wayland surface (SDL3 video, fractional scaling): the picture is exactly the
// monitor's pixels. PS2XGS_X11=1 = the old X11 window. Hidden test windows stay on X11.
struct SDL_Window; static SDL_Window* s_sdlWin = nullptr;
static int ps2x_mkdir(const char* p, int m) { return mkdir(p, static_cast<mode_t>(m)); }
static int ps2x_setenv(const char* k, const char* v, int ow) { return setenv(k, v, ow); }
#endif
static WindowInfo s_wi;
static std::atomic<bool> s_shutdown_requested{false};

// ---- ps2x: game menu (ImGui in the game window, gamepad/keyboard/mouse), settings in ~/.config/<name> ----
#include "imgui.h"
#include "imgui_internal.h"
#if defined(PS2X_ARMSX2)
// ARMSX2's ImGui is older: PushFont(font) only. The size goes through the font scale of the window.
namespace ImGui { inline void PushFont(ImFont* f, float) { PushFont(f); } }
#endif


// Per-window text scale for the settings menu. Newer Dear ImGui (1.92, Linux build) drops SetWindowFontScale when
// obsolete functions are disabled, so set the window field directly there.
static void menuFontScale(float s)
{
#if IMGUI_VERSION_NUM >= 19200
	ImGuiWindow* w = ImGui::GetCurrentWindow();
	w->FontWindowScale = s;
	ImGui::UpdateCurrentFontSize(0.0f);
#else
	ImGui::SetWindowFontScale(s);
#endif
}
#include "common/HTTPDownloader.h"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#endif
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/GS/Renderers/HW/GSTextureReplacements.h"
#include "pcsx2/GS/Renderers/Common/GSRenderer.h"
#include <filesystem>
#include <set>
#include <fstream>
#include <sstream>
#include <vector>
#include <fstream>
#include <sys/stat.h>
namespace ps2xshader { std::atomic<int> fertig{0}, gesamt{0}; std::atomic<long long> seit{0}, zuletzt{0}; std::mutex m; std::string hinweis; long long hinweisAb = 0; }   // 20 Dec 2026: shader progress from the renderer
namespace ps2xosd { std::atomic<u32> btns{0}, axes{0x80808080u}, keyBtns{0}; std::atomic<bool> ego{false}, zoomAktiv{false}, mausDa{false}; std::atomic<bool> egoKlassisch{false};
	// MapMaker key help: the game reports the MapMaker (text id 8), keyboard/mouse use is time-stamped (steady_clock ms)
	std::atomic<bool> mapmaker{false}; std::atomic<long long> tastMs{0};
	// Online+ impact: time of the last hit / kill reported by the game (steady_clock ms), counters to detect new events
	std::atomic<long long> trefferMs{0}, killMs{0}; std::atomic<int> trefferN{0}, killN{0};
	// Online+ arcade layer: damage edge flash, multi-kill / streak announcer
	std::atomic<long long> schadenMs{0}; std::atomic<int> schadenStaerke{0}, todN{0};
	// low stimulus: time of the last hard camera cut reported by the game (soft cuts overlay)
	std::atomic<long long> schnittMs{0};
	std::mutex am; std::string ansText; long long ansMs = 0; int ansStufe = 0; int kette = 0, serie = 0; long long letzterKillMs = 0;
	long long jetztMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); } }
// Online+ fonts (SIL OFL, shipped in resources/fonts): Michroma = wide arcade headline face, Rajdhani = compact text face.
// Loaded lazily on the GUI thread; reloaded if the font atlas was rebuilt. nullptr -> default font.
namespace ps2xschrift
{
	ImFont* laden(const char* datei, ImFont*& f)
	{
		ImFontAtlas* at = ImGui::GetIO().Fonts;
		if (f) { for (ImFont* x : at->Fonts) if (x == f) return f; f = nullptr; }
		static int fehlversuche = 0;
		if (fehlversuche > 8) return nullptr;
		const std::string p = EmuFolders::GetOverridableResourcePath(std::string("fonts" FS_OSPATH_SEPARATOR_STR) + datei);
		ImFontConfig fc; fc.OversampleH = 2;
		f = at->AddFontFromFileTTF(p.c_str(), 0.0f, &fc);
		if (!f) ++fehlversuche;
		return f;
	}
	ImFont* kopf() { static ImFont* f = nullptr; return laden("Michroma-Regular.ttf", f); }
	ImFont* text() { static ImFont* f = nullptr; return laden("Rajdhani-SemiBold.ttf", f); }
	ImFont* fett() { static ImFont* f = nullptr; return laden("Rajdhani-Bold.ttf", f); }
}
// Online+ progression (local): XP for hits/kills, levels, saved in stats.ini next to the settings
namespace ps2xstats { void treffer(); void kill(); int level(); long long xp(); long long xpFuer(int lvl); int kills(); int hits(); } // input last delivered to the game
// Online+ ranks: one title per 5 levels (level 50 = Legend)
static const char* ps2xRang(int lv)
{
	static const char* r[] = {"RECRUIT", "PRIVATE", "CORPORAL", "SERGEANT", "LIEUTENANT", "CAPTAIN", "MAJOR", "COLONEL", "COMMANDER", "GENERAL", "LEGEND"};
	return r[std::clamp(lv / 5, 0, 10)];
}
static ImU32 ps2xRangFarbe(int lv)
{
	static const ImU32 f[] = {IM_COL32(170, 170, 170, 255), IM_COL32(150, 200, 120, 255), IM_COL32(110, 200, 170, 255), IM_COL32(100, 170, 255, 255), IM_COL32(150, 130, 255, 255),
		IM_COL32(220, 120, 255, 255), IM_COL32(255, 120, 170, 255), IM_COL32(255, 150, 80, 255), IM_COL32(255, 200, 60, 255), IM_COL32(255, 230, 120, 255), IM_COL32(255, 245, 200, 255)};
	return f[std::clamp(lv / 5, 0, 10)];
}
// Achievement popups (ps2xgs_text id 9, 6 Dec): the game side evaluates the achievement list and hands over every new
// unlock as "title\tdescription\tpoints\tunlocked\ttotal". Shown one after another, 5.5 s each, top centre.
namespace ps2xklang { void erfolg(int art, int vol); }   // achievement sound (defined with the Online+ sounds)
namespace ps2xerfolg
{
	struct E { std::string titel, text; int punkte = 0, frei = 0, gesamt = 0; };
	std::mutex m; std::deque<E> warte; E aktuell; long long seit = 0; bool da = false, klang = false;
}
// Online+ killfeed / scoreboard data from the game (ps2xgs_text)
namespace ps2xfeed
{
	struct Zeile { std::string killer, opfer; int fl; long long ms; };
	std::mutex m; std::vector<Zeile> zeilen; std::string tafel;
	std::string info;                      // header of the scoreboard from the game: "mode\tmap\trules\tlobby" (text 6), empty outside lobby matches
	std::atomic<bool> tab{false};          // Tab held (keyboard) -> Online+ scoreboard
	std::atomic<long long> tafelMs{0};     // last scoreboard data from the game (= a match is running)
	bool imMatch() { return ps2xosd::jetztMs() - tafelMs.load() < 2000; }
}
// Screenshots at internal resolution: with the aspect ratio "fill the window" (Stretch) PCSX2 does not know the display
// ratio and writes the file as 4:3 - the wide picture came out squeezed. Hand over the window ratio for the file.
static void ps2xShotAspect()
{
	if (EmuConfig.GS.AspectRatio == AspectRatioType::Stretch && s_wi.surface_width && s_wi.surface_height)
		EmuConfig.CurrentCustomAspectRatio = static_cast<float>(s_wi.surface_width) / static_cast<float>(s_wi.surface_height);
	else
		EmuConfig.CurrentCustomAspectRatio = 0.0f;
}
// Hotkeys: F9 FPS-Anzeige, F10 Turbo (ohne Bildratenbegrenzung), F12 Screenshot; kurze Einblendung (Toast)
// ps2x: MTGS::RunOnGSThread writes the MTGS ring, which has exactly one producer: the CPU thread (live playback).
// Calls from other threads (screenshots from the port, hotkeys, recording start/stop) raced with the GIF packets of
// the CPU thread and corrupted the ring: garbage transfers (black picture) and jumps to invalid addresses (GS crash).
// gsCall() hands such work to the CPU thread, which passes it on in its hook (ps2xmenu::cpuHook).
namespace ps2xgsq
{
	std::mutex m;
	std::vector<std::function<void()>> q;
	std::atomic<bool> aktiv{false};
	std::atomic<std::thread::id> cpu{};
	void drain()
	{
		cpu.store(std::this_thread::get_id());
		aktiv.store(true);
		std::vector<std::function<void()>> v;
		{ std::lock_guard<std::mutex> lk(m); v.swap(q); }
		for (auto& f : v) MTGS::RunOnGSThread(std::move(f));
	}
}
static void gsCall(std::function<void()> f)
{
	if (!ps2xgsq::aktiv.load() || std::this_thread::get_id() == ps2xgsq::cpu.load())
	{
		MTGS::RunOnGSThread(std::move(f));
		return;
	}
	std::lock_guard<std::mutex> lk(ps2xgsq::m);
	ps2xgsq::q.push_back(std::move(f));
}

namespace ps2xhot
{
	std::atomic<bool> turbo{false};
	std::mutex tm;
	std::string toastText;
	std::chrono::steady_clock::time_point toastAt{};
	void toast(std::string t) { std::lock_guard<std::mutex> lk(tm); toastText = std::move(t); toastAt = std::chrono::steady_clock::now(); }
	// Video recording (PCSX2 GSCapture through ffmpeg): F8 on/off, PS2XGS_CAPTURE=<file.mp4> starts at the first frame.
	// Internal resolution, 60 frames/s, with sound. Codec/bitrate: PS2XGS_CAPTURE_CODEC (default libx264), PS2XGS_CAPTURE_KBPS (default 40000).
	// Free camera (dev mode): F7 on/off, PS2XGS_FREECAM=1 from the start. The runtime then flies the player through the
	// level with mouse + WASD (Space/Ctrl up/down, Shift faster); game input is frozen.
	std::atomic<bool> freecam{[] { const char* e = std::getenv("PS2XGS_FREECAM"); return e && *e == '1'; }()};
	std::atomic<bool> aufnahme{false};
	std::string aufnahmeDatei;
	void aufnahmeStart(std::string datei)
	{
		aufnahmeDatei = datei;
		aufnahme.store(true);
		// 59.94 Hz directly: in the bridge's live mode the GS state does not always know the TV mode (SMODE1 still empty),
		// then GSBeginCapture returns fps = 0 and the encoder refuses ("timebase not set").
		gsCall([datei]() {
			if (!g_gs_renderer) return;
			// Recording settings directly in GSConfig (the values from toSettings do not arrive here)
			const auto envOr = [](const char* k, const char* d) { const char* e = std::getenv(k); return (e && *e) ? e : d; };
			GSConfig.VideoCaptureCodec = envOr("PS2XGS_CAPTURE_CODEC", "libx264");
			GSConfig.VideoCaptureBitrate = std::atoi(envOr("PS2XGS_CAPTURE_KBPS", "40000"));
			GSConfig.EnableVideoCaptureParameters = true;
			GSConfig.VideoCaptureParameters = envOr("PS2XGS_CAPTURE_PARAMS", "crf=16:preset=veryfast");
			GSConfig.CaptureContainer = "mp4";
			GSConfig.EnableVideoCapture = true;
			// Sound: off in unpaced test runs (PS2XGS_CAPTURE_AUDIO=0) - otherwise the sound runs away from the picture, the audio
			// buffer blocks the game thread in DeliverAudioPacket and everything stalls (gdb stacks ts2_366)
			GSConfig.EnableAudioCapture = std::atoi(envOr("PS2XGS_CAPTURE_AUDIO", "1")) != 0;
			GSConfig.AudioCaptureCodec = "aac";
			GSConfig.AudioCaptureBitrate = 192;
#ifdef _WIN32
			// The FFmpeg DLLs are in <gs>\ffmpeg\ and NOT on the search path: DLLs of the same name in PATH could otherwise be
			// loaded by foreign modules in the process (overlays, capture hooks). Preload them here by full path; PCSX2 then finds them.
			{
				const std::string root = envOr("PS2XGS_APPROOT", ".");
				for (const char* n : {"avutil-60.dll", "swresample-6.dll", "swscale-9.dll", "avcodec-62.dll", "avformat-62.dll"})
				{
					const std::wstring w = StringUtil::UTF8StringToWideString(root + "\\ffmpeg\\" + n);
					LoadLibraryExW(w.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
				}
			}
#endif
			GSVector2i res = g_gs_renderer->GetInternalResolution();
			if (res.x <= 0 || res.y <= 0) // no frame yet: derive from scale x PS2 picture (640x448)
				res = GSVector2i(static_cast<int>(640 * EmuConfig.GS.UpscaleMultiplier), static_cast<int>(448 * EmuConfig.GS.UpscaleMultiplier));
			// Limit the recording height (default 1080 lines, PS2XGS_CAPTURE_HOEHE): at full 6x/8x resolution x264 cannot do
			// 60 frames/s; the game then waits for the encoder (low frame rate, and with sound the audio buffer blocks)
			const int maxH = std::max(448, std::atoi(envOr("PS2XGS_CAPTURE_HOEHE", "1080")));
			if (res.y > maxH) { res.x = static_cast<int>(static_cast<long long>(res.x) * maxH / res.y); res.y = maxH; }
			res.x &= ~1; res.y &= ~1;
			const float aspekt = (EmuConfig.GS.AspectRatio == AspectRatioType::R16_9) ? 16.0f / 9.0f : (EmuConfig.GS.AspectRatio == AspectRatioType::Stretch ? 0.0f : 4.0f / 3.0f);
			GSConfig.VideoCaptureAutoResolution = false;
			GSConfig.VideoCaptureWidth = res.x; GSConfig.VideoCaptureHeight = res.y;
			GSCapture::BeginCapture(60.0f / 1.001f, res, aspekt, datei);
		});
		toast("Recording: " + datei + "  (F8 stops)");
	}
	// On exit: finish a running recording cleanly (moov atom), otherwise the file is unreadable
	void aufnahmeBeenden()
	{
		if (!aufnahme.exchange(false)) return;
		// shared: if the wait times out, the call must not write into this (then gone) stack frame
		auto fertig = std::make_shared<std::atomic<bool>>(false);
		gsCall([fertig]() { GSCapture::EndCapture(); fertig->store(true); });
		for (int i = 0; i < 600 && !fertig->load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
	void aufnahmeStopp()
	{
		aufnahme.store(false);
		gsCall([]() { GSCapture::EndCapture(); });
		toast("Recording saved: " + aufnahmeDatei);
	}
	std::string shotDir()
	{
		if (const char* e = std::getenv("PS2XGS_SHOTDIR"); e && *e) return e;
#ifdef _WIN32
		const char* home = std::getenv("USERPROFILE");
		const std::string h = home ? home : ".";
#else
		const char* home = std::getenv("HOME");
		const std::string h = home ? home : "/tmp";
#endif
		struct stat sb{};
		for (const char* sub : {"/Pictures", "/Bilder"})
			if (stat((h + sub).c_str(), &sb) == 0 && S_ISDIR(sb.st_mode)) { const std::string d = h + sub + "/TimeSplitters 2"; ps2x_mkdir(d.c_str(), 0755); return d; }
		const std::string d = h + "/.local/share/ts2-recomp-screenshots"; ps2x_mkdir(d.c_str(), 0755); return d;
	}
}
// Detect the Steam Deck / SteamOS game mode (Steam sets SteamDeck=1; otherwise board vendor "Valve")
static bool ps2xAufSteamDeck()
{
	static const bool deck = [] {
		if (const char* e = std::getenv("SteamDeck"); e && *e == '1') return true;
#ifndef _WIN32
		if (std::FILE* f = std::fopen("/sys/devices/virtual/dmi/id/board_vendor", "r"))
		{
			char b[32] = {};
			const size_t n = std::fread(b, 1, sizeof(b) - 1, f);
			std::fclose(f);
			return n >= 5 && std::string_view(b, 5) == "Valve";
		}
#endif
		return false;
	}();
	return deck;
}

// Overlays inside the game picture (not the window): PCSX2 letter-/pillarboxes the picture; everything drawn
// through ps2xImSpiel uses the picture size and is shifted into it when the scope ends.
void ps2xSpielRect(float* out4);   // GSRenderer.cpp
// Own TS2 renderer (10 Dec): the game hands in its own finished picture (ps2xgs_external_frame); it is drawn over
// PCSX2's picture in the same rectangle, under every overlay. Texture work only on the GS thread (draw()).
// ---- 11 Dec 2026, zero copy (Linux, PCSX2 on Vulkan): the own renderer writes its finished picture straight into GPU
// memory this device shares with it (VK_KHR_external_memory_fd, OpenGL imports it with GL_EXT_memory_object_fd).
// No read-back to the CPU, no copy, no upload: the picture goes buffer -> texture on the GPU. Three slots, so the
// renderer never writes the one being shown. PS2XGS_NULLKOPIE=0 = the old copy path.
namespace ps2xnull
{
#ifdef PS2X_NULLKOPIE
	std::atomic<int> bereit{-1};   // slot with a new picture (-1 = none)
	std::atomic<int> w{0}, h{0};
	std::atomic<long long> letzteMs{0};   // last picture through the shared slots
	bool an()
	{
		static const bool e = [] { const char* v = std::getenv("PS2XGS_NULLKOPIE"); return !(v && *v == '0'); }();
		return e && g_gs_device && g_gs_device->GetRenderAPI() == RenderAPI::Vulkan;
	}
	int anlegen(unsigned long long bytes, int* fds, unsigned long long* groessen, unsigned char* uuid)
	{
		if (!an()) return 0;
		bereit.store(-1);
		const int n = ps2xVkSharedAlloc(bytes, fds, groessen, uuid);
		if (n > 0) Console.WriteLn(fmt::format("[ps2xnull] {} shared picture slots of {} bytes (zero copy on)", n, bytes));
		else Console.Warning("[ps2xnull] shared slots not possible here, copy path stays");
		return n;
	}
#else
	bool an() { return false; }
	int anlegen(unsigned long long, int*, unsigned long long*, unsigned char*) { return 0; }
#endif
}

// 15 Dec 2026 (F1 photo: explanations cut off at the right edge): grey help text that wraps at the window edge
static void ps2xGrauUmbruch(const char* t)
{
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("%s", t);
	ImGui::PopStyleColor();
}
namespace ps2xext
{
	std::mutex mx;
	std::vector<u8> pixels; int w = 0, h = 0; bool neu = false;
	std::atomic<long long> lastMs{0};
	GSTexture* tex = nullptr;
	std::atomic<long long> mergedMs{0};   // last time the picture went into PCSX2's merged frame (then no overlay)
	std::atomic<int> monitorH{0};   // 17 Dec 2026: real pixel height of the monitor the window opened on (option 72)
	std::atomic<int> rechteck{0};   // picture rectangle in window pixels (w << 16 | h) for the renderer's own final scaling (option 71)
	void draw(ImDrawList* dl);
	// GS thread: upload a new picture into the texture (under mx)
	bool upload()
	{
#ifdef PS2X_NULLKOPIE
		{   // zero copy: a picture the own renderer left in a shared slot goes buffer -> texture on the GPU
			const int k = ps2xnull::bereit.exchange(-1);
			if (k >= 0 && k < 3 && ps2xnull::an())
			{
				const int sw = ps2xnull::w.load(), sh = ps2xnull::h.load();
				if (!tex || tex->GetWidth() != sw || tex->GetHeight() != sh)
				{
					if (tex) g_gs_device->Recycle(tex);
					tex = g_gs_device->CreateTexture(sw, sh, 1, GSTexture::Format::Color);
				}
				if (tex && ps2xVkSharedToTexture(tex, k, sw, sh))
				{
					static int n = 0; if (n++ < 2) Console.WriteLn(fmt::format("[ps2xnull] picture {}x{} from shared slot {} (no CPU copy)", sw, sh, k));
					neu = false;
					return true;
				}
			}
		}
#endif
		if (neu && w > 0 && h > 0)
		{
			if (!tex || tex->GetWidth() != w || tex->GetHeight() != h)
			{
				if (tex) g_gs_device->Recycle(tex);
				tex = g_gs_device->CreateTexture(w, h, 1, GSTexture::Format::Color);
			}
			if (tex) tex->Update(GSVector4i(0, 0, w, h), pixels.data(), w * 4);
			neu = false;
		}
		return tex != nullptr;
	}
}
void ps2xPacingTick()
{	// 19 Dec 2026: pacing as the screen sees it. Called after each present (GSRenderer::EndPresentFrame), and with V-Sync the present
		// waits for the display, so the time between presents is how long the previous picture stayed on screen. Against the 16.7 ms of
		// a 60 Hz game: "long" = it stayed a refresh too long (a repeat), "short" = one too short. Every 10 s in the log.
		using clk = std::chrono::steady_clock;
		static clk::time_point last{}, since = clk::now(); static uint32_t n = 0, lang = 0, kurz = 0; static double mx = 0, summe = 0;
		const clk::time_point now = clk::now();
		if (last.time_since_epoch().count() != 0)
		{
			const double ms = std::chrono::duration<double, std::milli>(now - last).count();
			if (ms < 200.0) { ++n; summe += ms; mx = std::max(mx, ms); if (ms > 19.0) ++lang; else if (ms < 14.4) ++kurz; }
		}
		last = now;
		if (now - since >= std::chrono::seconds(10))
		{
			std::fprintf(stderr, "[pacing] pictures %u, average %.2f ms, held too long (>19 ms) %u, too short (<14.4 ms) %u, longest %.1f ms\n", n, n ? summe / n : 0.0, lang, kurz, mx);
			since = now; n = lang = kurz = 0; mx = summe = 0;
		}
}
// GSRenderer::Merge / PresentCurrentFrame: the own renderer's picture becomes PCSX2's frame, scaled to the frame size, so
// all of PCSX2's post effects (shade boost, FXAA, CAS, TV shaders, sharp bilinear) apply to it. false = no recent picture.
bool ps2xExtRecent() { return ps2xosd::jetztMs() - ps2xext::lastMs.load() <= 500; }
bool ps2xExtMerge(GSTexture* dst, int fw, int fh)
{
	if (!g_gs_device || !dst || fw <= 0 || fh <= 0) return false;
	{ static int n = 0; if (n < 3 && ps2xosd::jetztMs() - ps2xext::lastMs.load() > 500) { ++n; std::fprintf(stderr, "[ps2xext] merge without own picture (last %lld ms ago)\n", static_cast<long long>(ps2xosd::jetztMs() - ps2xext::lastMs.load())); } }
	if (ps2xosd::jetztMs() - ps2xext::lastMs.load() > 500) return false;
	{
		std::lock_guard<std::mutex> lk(ps2xext::mx);
		if (!ps2xext::upload()) return false;
	}
	{	// once per minute in the log: proof that the picture goes through PCSX2's post effects
		static int64_t logMs = -60000;
		if (ps2xosd::jetztMs() - logMs >= 60000) { logMs = ps2xosd::jetztMs(); std::fprintf(stderr, "%s\n", fmt::format("[ps2xext] merged {}x{} into {}x{} (shadeboost {}, fxaa {}, cas {}, tv {})", ps2xext::tex ? ps2xext::tex->GetWidth() : 0, ps2xext::tex ? ps2xext::tex->GetHeight() : 0, fw, fh, GSConfig.ShadeBoost ? 1 : 0, GSConfig.FXAA ? 1 : 0, static_cast<int>(GSConfig.CASMode), GSConfig.TVShader).c_str()); }
	}
	g_gs_device->StretchRect(ps2xext::tex, GSVector4(0, 0, 1, 1), dst, GSVector4(0.0f, 0.0f, static_cast<float>(fw), static_cast<float>(fh)), ShaderConvert::COPY, Filter::Biln);
	ps2xext::mergedMs.store(ps2xosd::jetztMs());
	return true;
}
// 31 Dec 2026 (launcher settings audit): with sharpening, FXAA, colour and TV filter all off the own picture goes straight
// to the window and PCSX2 never presents a frame, so its picture rectangle (ps2xSpielRect) stays empty or old. Every
// user fell back to "the whole window" then: in a window that is not 16:9 the picture was stretched, and overlays sat
// on the stretched area. Without a fresh PCSX2 frame the rectangle is worked out here from the window and the format.
static void ps2xSpielRectFest(float* r)
{
	ps2xSpielRect(r);
	if (ps2xosd::jetztMs() - ps2xext::mergedMs.load() < 250 && r[2] - r[0] >= 16.0f && r[3] - r[1] >= 16.0f) return;
	if (!g_gs_device) return;
	const float ww = static_cast<float>(g_gs_device->GetWindowWidth()), wh = static_cast<float>(g_gs_device->GetWindowHeight());
	if (ww < 16.0f || wh < 16.0f) return;
	const AspectRatioType at = EmuConfig.CurrentAspectRatio;
	const float a = at == AspectRatioType::Stretch ? 0.0f : (at == AspectRatioType::R16_9 ? 16.0f / 9.0f : 4.0f / 3.0f);
	float w = ww, h = wh;
	if (a > 0.0f) { if (ww > wh * a) w = std::floor(wh * a + 0.5f); else h = std::floor(ww / a + 0.5f); }
	const float x = std::floor((ww - w) * 0.5f), y = std::floor((wh - h) * 0.5f);
	r[0] = x; r[1] = y; r[2] = x + w; r[3] = y + h;
	static int n = 0; if (n < 2) { ++n; std::fprintf(stderr, "[ps2xgs] picture rectangle without a PCSX2 frame: %.0fx%.0f at %.0f,%.0f in %.0fx%.0f\n", w, h, x, y, ww, wh); }
}
// 31 Dec 2026: FPS display. PCSX2's counter shows the emulated GS rate (29.95 in levels that draw every second vsync)
// and a line "1280x896 Unknown Progressive", while 60 pictures a second reach the window. This counts the pictures the
// own renderer really sends, in-between frames included.
namespace ps2xfps
{
	std::atomic<int> bilder{0};
	void zeichnen(bool an)
	{
		static long long t0 = 0; static int wert = 0;
		const long long t = ps2xosd::jetztMs();
		if (t - t0 >= 500) { const int n = bilder.exchange(0); wert = t0 ? static_cast<int>(std::lround(n * 1000.0 / static_cast<double>(t - t0))) : 0; t0 = t; }
		static const bool showcase = std::getenv("PS2XGS_SHOWCASE") != nullptr;
		if (!an || showcase || wert <= 0) return;
		float r[4] = {0, 0, 0, 0}; ps2xSpielRectFest(r);
		const ImGuiIO& io = ImGui::GetIO();
		const float ww = g_gs_device ? static_cast<float>(g_gs_device->GetWindowWidth()) : io.DisplaySize.x;
		const float sk = ww > 0.0f ? io.DisplaySize.x / ww : 1.0f;
		const float rechts = (r[2] - r[0] >= 16.0f ? r[2] * sk : io.DisplaySize.x), oben = (r[3] - r[1] >= 16.0f ? r[1] * sk : 0.0f);
		char txt[24]; std::snprintf(txt, sizeof(txt), "%d FPS", wert);
		ImDrawList* dl = ImGui::GetForegroundDrawList();
		const float gr = std::max(14.0f, io.DisplaySize.y * 0.022f);
		const ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(gr, FLT_MAX, 0.0f, txt);
		const ImVec2 p(rechts - sz.x - gr * 0.6f, oben + gr * 0.4f);
		dl->AddText(ImGui::GetFont(), gr, ImVec2(p.x + 1.5f, p.y + 1.5f), IM_COL32(0, 0, 0, 200), txt);
		dl->AddText(ImGui::GetFont(), gr, p, IM_COL32(255, 255, 255, 235), txt);
	}
}
struct ps2xImSpiel
{
	ImDrawList* dl; int v0; ImVec2 o, ds;
	// centre of the whole game picture, relative to o. ds is clipped to the window: where the picture reaches past an
	// edge (16:9 fill, zoom), ds * 0.5 is the centre of the visible part only and the port crosshair sat beside the
	// real aim point (issues #25, #21: hip fire shots landed down and to the right of the dot).
	ImVec2 mitte;
	explicit ps2xImSpiel(ImDrawList* d) : dl(d), v0(d->VtxBuffer.Size)
	{
		const ImGuiIO& io = ImGui::GetIO();
		float r[4] = {0, 0, 0, 0}; ps2xSpielRectFest(r);
		const float ww = g_gs_device ? static_cast<float>(g_gs_device->GetWindowWidth()) : io.DisplaySize.x;
		const float sk = ww > 0.0f ? io.DisplaySize.x / ww : 1.0f;
		if (r[2] - r[0] < 16.0f || r[3] - r[1] < 16.0f) { o = ImVec2(0, 0); ds = io.DisplaySize; mitte = ImVec2(ds.x * 0.5f, ds.y * 0.5f); return; }
		o = ImVec2(std::max(0.0f, r[0] * sk), std::max(0.0f, r[1] * sk));
		ds = ImVec2(std::min(io.DisplaySize.x - o.x, (r[2] - r[0]) * sk), std::min(io.DisplaySize.y - o.y, (r[3] - r[1]) * sk));
		mitte = ImVec2((r[0] + r[2]) * 0.5f * sk - o.x, (r[1] + r[3]) * 0.5f * sk - o.y);
		static const bool lg = std::getenv("PS2XGS_KREUZ_LOG") != nullptr;
		if (lg) { static int n = 0; if ((n++ % 300) == 0) std::fprintf(stderr, "[kreuzmitte] rect %.1f %.1f %.1f %.1f sk %.3f window %.0fx%.0f o %.1f %.1f ds %.1f %.1f mitte %.1f %.1f (alt %.1f %.1f)\n",
			r[0], r[1], r[2], r[3], sk, io.DisplaySize.x, io.DisplaySize.y, o.x, o.y, ds.x, ds.y, mitte.x, mitte.y, ds.x * 0.5f, ds.y * 0.5f); }
	}
	~ps2xImSpiel() { for (int i = v0; i < dl->VtxBuffer.Size; ++i) { dl->VtxBuffer[i].pos.x += o.x; dl->VtxBuffer[i].pos.y += o.y; } }
};

void ps2xext::draw(ImDrawList* dl)
{
	if (!g_gs_device) return;
	if (ps2xosd::jetztMs() - lastMs.load() > 500) return;   // no picture from the game for half a second: PCSX2's stays
	if (ps2xosd::jetztMs() - mergedMs.load() < 250) return;   // already PCSX2's frame (with its post effects)
	{
		std::lock_guard<std::mutex> lk(mx);
		upload();
	}
	if (!tex) return;
	ps2xImSpiel spiel(dl);
	// 15 Dec 2026 (user: soft double picture, crooked sizes): the whole picture rectangle (not the part clipped to the window,
	// issue #25) goes to the renderer (option 71), which scales its picture to exactly that size itself (Lanczos, sharpening
	// after it). Then this is a 1:1 copy at whole pixels, no second soft stretch. PS2XGS_RECT1ZU1=0 = old way.
	static const bool einsZuEins = [] { const char* e = std::getenv("PS2XGS_RECT1ZU1"); return !(e && *e == '0'); }();
	float r4[4] = {0, 0, 0, 0}; ps2xSpielRectFest(r4);
	const ImGuiIO& io = ImGui::GetIO();
	const float ww = static_cast<float>(g_gs_device->GetWindowWidth());
	const float sk = ww > 0.0f ? io.DisplaySize.x / ww : 1.0f;
	const int rw = static_cast<int>(std::lround((r4[2] - r4[0]) * sk)), rh = static_cast<int>(std::lround((r4[3] - r4[1]) * sk));
	if (einsZuEins && rw >= 16 && rh >= 16 && rw < 32768 && rh < 32768)
	{
		ps2xext::rechteck.store((rw << 16) | rh);
		const ImVec2 a0(std::floor(r4[0] * sk + 0.5f), std::floor(r4[1] * sk + 0.5f));
		dl->AddImage(reinterpret_cast<ImTextureID>(tex->GetNativeHandle()), ImVec2(a0.x - spiel.o.x, a0.y - spiel.o.y), ImVec2(a0.x - spiel.o.x + rw, a0.y - spiel.o.y + rh));
	}
	else
		dl->AddImage(reinterpret_cast<ImTextureID>(tex->GetNativeHandle()), spiel.o, ImVec2(spiel.o.x + spiel.ds.x, spiel.o.y + spiel.ds.y));
	static long long shown = 0;
	if ((shown++ % 600) == 0) std::fprintf(stderr, "[ps2xgs] own renderer picture shown %lld (%dx%d in %.0fx%.0f)\n", shown, w, h, spiel.ds.x, spiel.ds.y);
}

#if defined(__ANDROID__)
// Android touch controls (4 Dec 2026): on-screen PS2 pad drawn over the game (ImGui foreground) when no gamepad is used.
// The runtime forwards the raw touch points (normalised 0..1) via ps2xgs_android_touch; hit tests, the floating sticks and
// the drawing all live here, so layout and look stay in one place. Bits as ps2xin: SELECT 0x1, L3 0x2, R3 0x4, START 0x8,
// UP 0x10, RIGHT 0x20, DOWN 0x40, LEFT 0x80, L2 0x100, R2 0x200, L1 0x400, R1 0x800, TRI 0x1000, CIRCLE 0x2000,
// CROSS 0x4000, SQUARE 0x8000. Left half: floating move stick, right half: floating look stick, buttons on top of both.
namespace ps2xin { extern std::atomic<bool> androidDa; }
namespace ps2xtouch
{
	struct Knopf { float x, y, r; u32 bit; const char* text; };
	// x as a fraction of the width, y and r as fractions of the height (keeps circles round on every aspect ratio)
	static const Knopf kKnoepfe[] = {
		{0.07f, 0.13f, 0.060f, 0x0100, "L2"}, {0.07f, 0.30f, 0.060f, 0x0400, "L1"},
		{0.93f, 0.13f, 0.060f, 0x0200, "R2"}, {0.93f, 0.30f, 0.075f, 0x0800, "R1"},
		{0.84f, 0.52f, 0.058f, 0x1000, "#tri"}, {0.84f, 0.84f, 0.058f, 0x4000, "#x"},
		{0.78f, 0.68f, 0.058f, 0x8000, "#sq"}, {0.90f, 0.68f, 0.058f, 0x2000, "#ci"},
		{0.10f, 0.47f, 0.036f, 0x0010, "#up"}, {0.10f, 0.63f, 0.036f, 0x0040, "#dn"},
		{0.06f, 0.55f, 0.036f, 0x0080, "#le"}, {0.14f, 0.55f, 0.036f, 0x0020, "#ri"},
		{0.43f, 0.07f, 0.038f, 0x0001, "SELECT"}, {0.57f, 0.07f, 0.038f, 0x0008, "START"},
		{0.50f, 0.07f, 0.038f, 0x0009, "#menu"},   // menu: Select + Start together
		{0.27f, 0.92f, 0.034f, 0x0002, "L3"}, {0.73f, 0.92f, 0.034f, 0x0004, "R3"},
	};
	constexpr int kN = sizeof(kKnoepfe) / sizeof(kKnoepfe[0]);
	constexpr float kStickR = 0.13f;   // full deflection after this distance (fraction of the height)
	struct Finger { int id; float x, y, x0, y0; int ziel; };   // ziel: button index, -1 left stick, -2 right stick
	static std::mutex s_m;
	static Finger s_f[10]; static int s_n = 0;
	static float s_seitenverh = 16.0f / 9.0f;   // width / height of the window
	static std::atomic<long long> s_zuletztMs{0};
	static u32 s_nachhalt = 0; static long long s_nachhaltBis = 0;   // short taps stay pressed >= 120 ms (the game polls per frame)
	static long long s_downMs[10] = {};
	static long long jetzt() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

	static int treffer(float x, float y)
	{
		// distance in height units: dx scaled by the aspect ratio
		int best = -1; float bd = 1e9f;
		for (int i = 0; i < kN; ++i)
		{
			const float dx = (x - kKnoepfe[i].x) * s_seitenverh, dy = y - kKnoepfe[i].y, d = std::sqrt(dx * dx + dy * dy);
			if (d < kKnoepfe[i].r * 1.25f && d < bd) { bd = d; best = i; }
		}
		if (best >= 0) return best;
		return x < 0.5f ? -1 : -2;
	}

	// Look input in height units (touch) -> mouse counts. ~120 deg per screen height at the default mouse sensitivity
	// (game side: 0.022 deg per count). PS2X_TOUCH_LOOK scales it (1 = default).
	static float s_restX = 0.f, s_restY = 0.f;
	std::atomic<int> s_lookPct{100}, s_gyroPct{100};   // from the settings menu (Controls, Touch screen), copied in ps2xin::pollPad
	static float lookFaktor() { static const float f = [] { const char* e = std::getenv("PS2X_TOUCH_LOOK"); const float v = (e && *e) ? std::strtof(e, nullptr) : 1.0f; return v > 0.05f ? v : 1.0f; }(); return f * s_lookPct.load() / 100.0f; }
	void schwenkZaehler(float cx, float cy)
	{
		s_restX += cx; s_restY += cy;
		const int ix = static_cast<int>(s_restX), iy = static_cast<int>(s_restY);
		s_restX -= ix; s_restY -= iy;
		if (ix || iy) { ps2xin::mausDX.fetch_add(ix); ps2xin::mausDY.fetch_add(iy); }
		ps2xin::mausGefangen.store(true);
	}
	static void schwenk(float dx, float dy) { const float k = 5400.f * lookFaktor(); schwenkZaehler(dx * k, dy * k); }

	// Runtime side: n points (id, x, y) that are down right now
	void setzen(int n, const float* p, float seitenverh)
	{
		std::lock_guard<std::mutex> lk(s_m);
		if (seitenverh > 0.1f) s_seitenverh = seitenverh;
		Finger neu[10]; int nn = 0;
		for (int i = 0; i < n && nn < 10; ++i)
		{
			const int id = static_cast<int>(p[i * 3]); const float x = p[i * 3 + 1], y = p[i * 3 + 2];
			Finger f{id, x, y, x, y, 0};
			bool alt = false;
			for (int k = 0; k < s_n; ++k) if (s_f[k].id == id)
			{
				// Swipe look (4 Dec): the right half and a finger held on R1 (fire while aiming) turn the view through the
				// same path as the PC mouse (ps2xgs_mouse -> fixed crosshair, direct view turn), not as a stick deflection.
				if (s_f[k].ziel == -2 || (s_f[k].ziel >= 0 && kKnoepfe[s_f[k].ziel].bit == 0x0800)) schwenk((x - s_f[k].x) * s_seitenverh, y - s_f[k].y);
				f = s_f[k]; f.x = x; f.y = y; alt = true; break;
			}
			if (!alt) f.ziel = treffer(x, y);
			neu[nn++] = f;
		}
		const long long t = jetzt();
		for (int k = 0; k < s_n; ++k)
		{
			bool weg = true; for (int i = 0; i < nn; ++i) if (neu[i].id == s_f[k].id) weg = false;
			if (weg && s_f[k].ziel >= 0 && t - s_downMs[k] < 120) { s_nachhalt |= kKnoepfe[s_f[k].ziel].bit; s_nachhaltBis = s_downMs[k] + 120; }
		}
		long long dms[10] = {};
		for (int i = 0; i < nn; ++i) { dms[i] = t; for (int k = 0; k < s_n; ++k) if (s_f[k].id == neu[i].id) dms[i] = s_downMs[k]; }
		std::copy(dms, dms + nn, s_downMs);
		std::copy(neu, neu + nn, s_f); s_n = nn;
		if (n > 0) s_zuletztMs.store(jetzt());
	}

	static u8 achse(float v) { const int i = static_cast<int>(std::lround(128.0f + std::clamp(v, -1.0f, 1.0f) * 127.0f)); return static_cast<u8>(std::clamp(i, 0, 255)); }

	// Pad state from the fingers; returns true when touch is in use (sticks then override the gamepad's)
	bool zustand(u32& btns, u32& axes)
	{
		std::lock_guard<std::mutex> lk(s_m);
		if (s_nachhalt && jetzt() < s_nachhaltBis) btns |= s_nachhalt; else s_nachhalt = 0;
		if (s_n == 0) return s_nachhalt != 0;
		float lx = 0, ly = 0, rx = 0, ry = 0; bool l = false, r = false;
		for (int i = 0; i < s_n; ++i)
		{
			const Finger& f = s_f[i];
			if (f.ziel >= 0) { btns |= kKnoepfe[f.ziel].bit; continue; }
			const float dx = (f.x - f.x0) * s_seitenverh / kStickR, dy = (f.y - f.y0) / kStickR;
			if (f.ziel == -1) { lx = dx; ly = dy; l = true; }   // right half: swipe look (schwenk), no stick
		}
		if (l || r)
		{
			const u32 a = axes;
			axes = (l ? achse(lx) : (a & 0xFF)) | ((l ? achse(ly) : ((a >> 8) & 0xFF)) << 8) |
				   ((r ? achse(rx) : ((a >> 16) & 0xFF)) << 16) | (static_cast<u32>(r ? achse(ry) : ((a >> 24) & 0xFF)) << 24);
		}
		return true;
	}

	extern std::atomic<long long> s_padMs;   // last real gamepad input (ps2xin)
	void zeichnen()
	{
		// hidden while a gamepad was used more recently than the touch screen (it comes back on the next touch)
		const long long tz = s_zuletztMs.load(), tp = s_padMs.load();
		if (tp > tz && tp > 0) return;
		// handhelds with built-in controls (AYN Thor, Odin, Retroid) and phones with a paired gamepad: no overlay until the
		// screen is touched for the first time
		if (tz == 0 && ps2xin::androidDa.load()) return;
		ImDrawList* dl = ImGui::GetForegroundDrawList();
		const ImVec2 ds = ImGui::GetIO().DisplaySize; const float H = ds.y, W = ds.x;
		std::lock_guard<std::mutex> lk(s_m);
		u32 gedrueckt = 0; for (int i = 0; i < s_n; ++i) if (s_f[i].ziel >= 0) gedrueckt |= 1u << s_f[i].ziel;
		for (int i = 0; i < kN; ++i)
		{
			const Knopf& k = kKnoepfe[i]; const ImVec2 c(k.x * W, k.y * H); const float r = k.r * H; const bool an = gedrueckt & (1u << i);
			dl->AddCircleFilled(c, r, an ? IM_COL32(94, 200, 224, 120) : IM_COL32(10, 16, 28, 70), 40);
			dl->AddCircle(c, r, IM_COL32(220, 235, 245, an ? 200 : 110), 40, std::max(1.5f, H * 0.003f));
			const ImU32 fc = IM_COL32(235, 245, 250, an ? 230 : 160); const float lw = std::max(2.0f, r * 0.11f), q = r * 0.42f;
			const std::string t = k.text;
			if (t == "#tri") dl->AddTriangle(ImVec2(c.x, c.y - q), ImVec2(c.x + q * 0.95f, c.y + q * 0.6f), ImVec2(c.x - q * 0.95f, c.y + q * 0.6f), IM_COL32(80, 220, 170, an ? 255 : 200), lw);
			else if (t == "#x") { const ImU32 cc = IM_COL32(120, 170, 255, an ? 255 : 200); dl->AddLine(ImVec2(c.x - q, c.y - q), ImVec2(c.x + q, c.y + q), cc, lw); dl->AddLine(ImVec2(c.x - q, c.y + q), ImVec2(c.x + q, c.y - q), cc, lw); }
			else if (t == "#sq") dl->AddRect(ImVec2(c.x - q * 0.8f, c.y - q * 0.8f), ImVec2(c.x + q * 0.8f, c.y + q * 0.8f), IM_COL32(240, 140, 220, an ? 255 : 200), 0.0f, 0, lw);
			else if (t == "#ci") dl->AddCircle(c, q * 0.9f, IM_COL32(255, 110, 110, an ? 255 : 200), 32, lw);
			else if (t == "#up" || t == "#dn" || t == "#le" || t == "#ri")
			{
				const float a = (t == "#up") ? -1.5708f : (t == "#dn") ? 1.5708f : (t == "#le") ? 3.14159f : 0.0f; const float z = q * 0.9f;
				auto pt = [&](float w, float d) { return ImVec2(c.x + std::cos(a + w) * d, c.y + std::sin(a + w) * d); };
				dl->AddTriangleFilled(pt(0.0f, z), pt(2.3f, z), pt(-2.3f, z), fc);
			}
			else if (t == "#menu") { for (int l = -1; l <= 1; ++l) dl->AddLine(ImVec2(c.x - q, c.y + l * q * 0.6f), ImVec2(c.x + q, c.y + l * q * 0.6f), fc, lw * 0.8f); }
			else
			{
				const float fs = t.size() > 3 ? r * 0.42f : r * 0.75f;
				const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, k.text);
				dl->AddText(ImGui::GetFont(), fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), fc, k.text);
			}
		}
		for (int i = 0; i < s_n; ++i)
		{
			const Finger& f = s_f[i]; if (f.ziel != -1) continue;
			const ImVec2 o(f.x0 * W, f.y0 * H); const float R = kStickR * H;
			float dx = (f.x - f.x0) * W, dy = (f.y - f.y0) * H; const float d = std::sqrt(dx * dx + dy * dy);
			if (d > R) { dx *= R / d; dy *= R / d; }
			dl->AddCircleFilled(o, R, IM_COL32(10, 16, 28, 60), 48);
			dl->AddCircle(o, R, IM_COL32(220, 235, 245, 90), 48, std::max(1.5f, H * 0.003f));
			dl->AddCircleFilled(ImVec2(o.x + dx, o.y + dy), R * 0.42f, IM_COL32(94, 200, 224, 140), 40);
		}
	}
}
#endif

namespace ps2xmenu
{
	std::atomic<bool> open{false};
	std::atomic<bool> applyPending{false};
	std::atomic<bool> fsPending{false};
	std::atomic<u32> nav{0};          // held menu keys: 1 up 2 down 4 left 8 right 16 OK 32 back
	std::atomic<int> lernAktion{-1}, lernPlatz{0};   // Binding: next key/mouse button for this action
	std::atomic<double> lernAb{0.0};                  // ImGui time from which input counts (not the click itself)
	std::atomic<int> lernCode{0};                     // code captured by the window thread (0 = none yet, -1 = cancelled)
	std::atomic<int> mouseX{-1}, mouseY{-1};
	std::atomic<u32> mouseBtn{0};
	std::atomic<int> wheel{0};
	std::atomic<bool> latch{false};   // after closing: game input only after everything is released
	std::atomic<bool> gameWide{false};
	std::atomic<bool> active{false};   // menu/settings active (not in windowless test runs) // the game renders in its own 16:9 mode (set_screen_wide_and_progressive)

	// Game-specific texts through the environment (start script), default: TimeSplitters 2
	const char* envOr(const char* k, const char* d) { const char* e = std::getenv(k); return (e && *e) ? e : d; }
	const char* spielTitel() { return envOr("PS2XGS_TITEL", "TIMESPLITTERS 2"); }
	const char* cfgName() { return envOr("PS2XGS_CFGNAME", "ts2-recomp"); }
	// Edition: "onlineplus" = TimeSplitters 2 Online+ (separate game: impact effects, progression, Online+ menu); otherwise original
	bool onlinePlus() { static const bool v = [] { const char* e = std::getenv("PS2XGS_EDITION"); const char* t = std::getenv("TS2_IMPACT"); return (e && std::string_view(e) == "onlineplus") || (t && *t == '1'); }(); return v; }
	std::atomic<bool> opOeffnen{false};   // the game's main menu item "Online+" was selected
	std::atomic<int> botAnfrage{0};       // quick bot match requested in the hub (code for the runtime, option 18)
	const char* startName() { return envOr("PS2XGS_STARTNAME", "the launcher"); }
	const char* speicherHinweis() { return envOr("PS2XGS_SPEICHERHINWEIS", "Saving works in the game as on the PS2."); }

	// ---- Menuesprache: Quelltexte englisch, deutsche Uebersetzung per Tabelle (Einstellung "sprache", -1 = automatisch) ----
	std::atomic<int> sprache{0}; // 0 English, 1 Deutsch
	int spracheAuto()
	{
#ifdef _WIN32
		return (GetUserDefaultUILanguage() & 0x3FF) == 0x07 ? 1 : 0;
#else
		const char* l = std::getenv("LC_ALL"); if (!l || !*l) l = std::getenv("LC_MESSAGES"); if (!l || !*l) l = std::getenv("LANG");
		return (l && l[0] == 'd' && l[1] == 'e') ? 1 : 0;
#endif
	}
	const char* tr(const char* en)
	{
		if (sprache.load() != 1) return en;
		static const std::unordered_map<std::string_view, const char*> de = {
			{"Settings", "Einstellungen"}, {"Gamepad", "Gamepad"}, {"Turn speed", "Drehgeschwindigkeit"}, {"Modern aiming (right stick turns the view, crosshair fixed in the centre)", "Modernes Zielen (rechter Stick dreht die Sicht, Fadenkreuz fest in der Mitte)"}, {"Off = the original PS2 controls. On: L2 zooms, shots land on the crosshair.", "Aus = die Original-PS2-Steuerung. An: L2 zoomt, Schuesse treffen das Fadenkreuz."}, {"Unlock everything (levels, characters, cheats)", "Alles freischalten (Level, Charaktere, Cheats)"}, {"Only while this is on. Your own progress and save data stay untouched.", "Nur solange dies an ist. Eigener Fortschritt und Spielstand bleiben unveraendert."}, {"Extended Easy Mode (full levels on Easy)", "Erweiterter Leicht-Modus (volle Level auf Leicht)"}, {"Normal and Hard do not change.", "Normal und Schwer bleiben unveraendert."}, {"Earlier voice takes (found on the disc)", "Fruehere Sprachaufnahmen (auf der Disc gefunden)"}, {"MapMaker enemy spawns (0 = original 10)", "MapMaker-Gegnerspawns (0 = Original 10)"}, {"Louie Bignose uses the voice recorded for him first. Takes effect on the next match.", "Louie Bignose spricht mit seiner zuerst aufgenommenen Stimme. Wirkt ab dem naechsten Match."}, {"Saving works in the game as on the PS2.", "Gespeichert wird im Spiel wie auf der PS2."}, {"Saving works in the game as on the PS2 (profile, options and progress).", "Gespeichert wird im Spiel wie auf der PS2 (Profil, Optionen und Fortschritt)."}, {"Display", "Anzeige"}, {"Picture", "Bild"}, {"Audio", "Ton"}, {"Controls", "Steuerung"}, {"F1 only", "Nur F1"}, {"Extra menu key (besides F1)", "Zusaetzliche Menuetaste (neben F1)"}, {"Crystal Cut", "Crystal Cut"}, {"Presets", "Voreinstellungen"}, {"A preset changes only the settings it is about. Everything can be changed afterwards.", "Eine Voreinstellung aendert nur die Einstellungen, um die es ihr geht. Alles laesst sich danach weiter anpassen."}, {"Crystal Cut (everything on)", "Crystal Cut (alles an)"}, {"Original (PS2)", "Original (PS2)"}, {"Steam Deck 60 fps", "Steam Deck 60 fps"}, {"Low stimulus", "Reizarm"}, {"1440p performance", "1440p Leistung"}, {"Graphics", "Grafik"}, {"Sound", "Sound"}, {"PAUSE", "PAUSE"}, {"Picture size", "Bildgroesse"}, {"Remaster", "Remaster"}, {"Original", "Original"}, {"2x sharp, effects on", "2x scharf, Effekte an"}, {"1x plus FSR, Deck and laptop", "1x plus FSR, Deck und Laptop"}, {"like on the PS2", "wie auf der PS2"}, {"1x, no filters", "1x, keine Filter"}, {"Advanced: frame size, texture filtering", "Erweitert: Bildgroesse, Texturfilter"}, {"A select   B back   F1 close   F12 screenshot", "A waehlen   B zurueck   F1 schliessen   F12 Foto"}, {"Restored content", "Wiederhergestellte Inhalte"}, {"Content cut from the game, found on the disc and brought back. (restart) = takes effect after a restart.", "Aus dem Spiel geschnittene Inhalte, auf der Disc gefunden und zurueckgeholt. (Neustart) = wirkt nach einem Neustart."}, {"(restart)", "(Neustart)"}, {"All restored content", "Alle wiederhergestellten Inhalte"}, {"Game modes", "Spielmodi"}, {"Changes to the game modes and their rules.", "Aenderungen an den Spielmodi und ihren Regeln."}, {"All game mode changes", "Alle Spielmodus-Aenderungen"}, {"Game extensions", "Spielerweiterungen"}, {"Additions of this port that were never in the game: bigger MapMaker, co-op, comfort.", "Erweiterungen dieses Ports, die nie im Spiel waren: groesserer MapMaker, Koop, Komfort."}, {"All game extensions", "Alle Spielerweiterungen"}, {"More arcade maps", "Mehr Arcade-Karten"}, {"Chicago, Atom Smasher, NeoTokyo, Spacestation and Robot Factory join the arcade map list.", "Chicago, Atom Smasher, NeoTokyo, Spacestation und Robot Factory kommen in die Arcade-Kartenliste."}, {"Planet X in arcade", "Planet X im Arcade"}, {"Planet X can be played in Deathmatch modes.", "Planet X ist in den Deathmatch-Modi spielbar."}, {"Chicago spawn points", "Chicago-Spawnpunkte"}, {"Chicago uses the 19 spawn points of its story setup in arcade.", "Chicago nutzt im Arcade die 19 Spawnpunkte aus seinem Story-Aufbau."}, {"More characters", "Mehr Figuren"}, {"25 extra characters in the character select, John Vattic included.", "25 zusaetzliche Figuren in der Auswahl, John Vattic eingeschlossen."}, {"Restored names", "Wiederhergestellte Namen"}, {"Cut characters and items get their proper names.", "Gestrichene Figuren und Gegenstaende bekommen ihre richtigen Namen."}, {"More modes", "Mehr Modi"}, {"One on One, plus Dam and Wild West in Flame Tag and Virus.", "One on One, dazu Dam und Wild West in Flame Tag und Virus."}, {"Thief with teams", "Thief mit Teams"}, {"Thief can be played with or without teams.", "Thief geht mit oder ohne Teams."}, {"Virus until all are infected", "Virus bis alle infiziert sind"}, {"A Virus round only ends when every player is infected, not at the last survivor.", "Eine Virus-Runde endet erst, wenn alle infiziert sind, nicht schon beim letzten Überlebenden."}, {"Skating cheat", "Skating-Cheat"}, {"The cut Skating cheat can be unlocked again.", "Der gestrichene Skating-Cheat laesst sich wieder freischalten."}, {"Gothic tile set", "Gothic-Kachelsatz"}, {"The cut Gothic tile set in the MapMaker.", "Der gestrichene Gothic-Kachelsatz im MapMaker."}, {"Desert Eagle texture", "Desert-Eagle-Textur"}, {"Levels without the Desert Eagle texture get it delivered, no more white gun.", "Level ohne Desert-Eagle-Textur bekommen sie nachgeliefert, keine weisse Waffe mehr."}, {"Cut story enemies", "Gestrichene Story-Gegner"}, {"Lean Molly and Ample Sally in Wild West, Marco the Snitch and the Reaper Splitter in Notre Dame.", "Lean Molly und Ample Sally in Wild West, Marco the Snitch und der Reaper Splitter in Notre Dame."}, {"MapMaker Story co-op", "MapMaker-Story-Koop"}, {"MapMaker story maps are played by every connected controller (2 to 4 players). One controller = solo.", "MapMaker-Storykarten spielt jeder angeschlossene Controller mit (2 bis 4 Spieler). Ein Controller = solo."}, {"How many enemy spawn points a MapMaker map may hold.", "Wie viele Gegner-Spawnpunkte eine MapMaker-Karte haben darf."}, {"Profiles", "Profile"}, {"A profile keeps every setting (picture, controls, sound, restored content). Load it any time.", "Ein Profil merkt sich alle Einstellungen (Bild, Steuerung, Ton, wiederhergestellte Inhalte). Jederzeit ladbar."}, {"Profile name", "Profilname"}, {"Save as profile", "Als Profil speichern"}, {"Load", "Laden"}, {"Overwrite", "Ueberschreiben"}, {"Delete", "Loeschen"}, {"Saved: ", "Gespeichert: "}, {"Loaded: ", "Geladen: "}, {"Deleted: ", "Geloescht: "}, {"Could not save the profile.", "Profil konnte nicht gespeichert werden."}, {"Restored content, presets and profiles: Crystal Cut tab.", "Wiederhergestellte Inhalte, Voreinstellungen und Profile: Reiter Crystal Cut."},
			{"Textures", "Texturen"}, {"Online", "Online"}, {"Save data", "Speicherstand"}, {"Language", "Sprache"},
			{"Preset", "Voreinstellung"}, {"Remaster (sharp)", "Remaster (scharf)"}, {"Original look", "Original-Look"}, {"Performance", "Leistung"},
			{"Internal resolution", "Interne Aufloesung"}, {"Aspect ratio", "Bildformat"}, {"Takes full effect after the next area change or restart.", "Wirkt ab dem naechsten Bereichswechsel bzw. Neustart voll."},
			{"Texture filtering", "Texturfilter"}, {"Anisotropic filtering", "Anisotrope Filterung"}, {"Trilinear filtering", "Trilineare Filterung"},
			{"Own renderer (beta)", "Eigener Renderer (Beta)"}, {"Draws the game on the GPU exactly like the PS2, with real anti-aliasing and more pictures per second.", "Zeichnet das Spiel exakt wie die PS2 auf der GPU, mit echter Kantenglaettung und mehr Bildern pro Sekunde."}, {"Use the own renderer", "Eigenen Renderer nutzen"},
			{"Draws the game on the GPU exactly like the PS2 (native resolution). Resolution, texture packs and PCSX2 filters do not apply to it.", "Zeichnet das Spiel auf der GPU genau wie die PS2 (native Aufloesung). Aufloesung, Texturpakete und PCSX2-Filter gelten dafuer nicht."},
			{"Anti-aliasing", "Kantenglaettung"}, {"Pictures per second", "Bilder pro Sekunde"}, {"In-between frames", "Zwischenbilder"},
			{"The game runs at 60. The renderer builds the pictures in between from the moving geometry. Interpolate shows them one frame later, extrapolate predicts them.", "Das Spiel laeuft mit 60. Der Renderer baut die Bilder dazwischen aus der bewegten Geometrie. Interpolieren zeigt sie einen Frame spaeter, Extrapolieren sagt sie voraus."},
			{"Applies on the next start.", "Wirkt ab dem naechsten Start."}, {"AMD FSR 1 upscaling", "AMD FSR 1 Hochskalierung"}, {"Graphics API", "Grafik-Schnittstelle"}, {"Internal resolution", "Interne Aufloesung"}, {"Every PS2 pixel is drawn as 4, 9 or 16 real pixels: more detail, no upscaler. The PS2 pixel the game reads stays exact.", "Jeder PS2-Pixel wird als 4, 9 oder 16 echte Pixel gezeichnet: mehr Details, kein Hochrechnen. Der PS2-Pixel, den das Spiel liest, bleibt exakt."},
			{"Fullscreen", "Vollbild"}, {"V-Sync", "V-Sync"}, {"Show FPS", "FPS-Anzeige"}, {"Open this menu at start", "Menue beim Spielstart zeigen"}, {"Input overlay (debug)", "Eingabe-Anzeige (Debug)"},
			{"Resolution & filtering", "Aufloesung & Filter"}, {"Window", "Fenster"},
			{"Original frame blending (ghosting when turning)", "Nachzieheffekt beim Drehen (wie Original)"},
			{"Original haze overlay (double image in the distance)", "Original-Dunstschleier (Doppelbild in der Ferne)"},
			{"Red tint when hit", "Rote Tönung bei Treffern"},
			{"Health arc when hit", "Lebensbogen bei Treffern"},
			{"Muzzle flash", "Mündungsfeuer"}, {"Explosions", "Explosionen"}, {"Lower = softer explosion flash and fireballs (low stimulus). 100 % = original.", "Weniger = sanfterer Explosionsblitz und Feuerbälle (reizarm). 100 % = Original."},
			{"0 % = no bright flash at the gun when you shoot (low stimulus). 100 % = original.", "0 % = kein heller Blitz an der Waffe beim Schießen (reizarm). 100 % = Original."},
			{"Soft scene cuts", "Weiche Szenenwechsel"},
			{"Hard camera cuts fade in from dark over a moment instead of jumping in one frame (low stimulus).", "Harte Kameraschnitte blenden kurz aus dem Dunklen ein, statt in einem Bild zu springen (reizarm)."},
			{"0 % = no red flash over the picture when you get hit (calmer, low stimulus). 100 % = original.", "0 % = kein roter Schleier über dem Bild bei Treffern (ruhiger, reizarm). 100 % = Original."},
			{"The PS2 game lays a stretched copy of the picture over the screen. At higher resolutions it looks like a second, shifted image. Off = clear picture.", "Das PS2-Spiel legt eine gestreckte Kopie des Bildes ueber den Schirm. In hoher Aufloesung wirkt das wie ein zweites, verschobenes Bild. Aus = klares Bild."},
			{"The PS2 game blends the previous frame half over the new one. Off = clear picture.", "Das Original blendet das vorige Bild halb ueber das neue (Geisterbilder). Aus = klares Bild."},
			{"Anti-aliasing (FXAA)", "Kantenglaettung (FXAA)"}, {"Sharpening (AMD CAS)", "Schaerfe (AMD CAS)"}, {"Sharpening strength", "Schaerfe-Staerke"},
			{"PS2 dithering", "PS2-Dithering"}, {"TV / CRT filter", "Bildfilter (TV/CRT)"}, {"Colour", "Farbe"}, {"Colour adjustment", "Farbanpassung"},
			{"Brightness", "Helligkeit"}, {"Contrast", "Kontrast"}, {"Saturation", "Saettigung"}, {"Reset colours", "Farben zuruecksetzen"},
			{"Post effects", "Effekte"}, {"Applies at the next start.", "Wirkt beim naechsten Spielstart."},
			{"Volume", "Lautstaerke"}, {"Achievement sound", "Erfolgs-Sound"}, {"Play", "Abspielen"}, {"Plays when you unlock an achievement.", "Ertoent, wenn du einen Erfolg freischaltest."}, {"Original sound chip (SPU2) at 48 kHz. Sound is paused while this menu is open.", "Original-Soundchip (SPU2) mit 48 kHz. Im Menue ist der Ton angehalten."},
			{"Gamepad", "Gamepad"}, {"Rumble", "Vibration"}, {"Rumble strength", "Vibrationsstaerke"},
			{"Any modern gamepad is detected automatically (Xbox, PlayStation, Switch, Deck).", "Jedes moderne Gamepad wird automatisch erkannt (Xbox, PlayStation, Switch, Deck)."},
			{"Mouse", "Maus"}, {"Mouse aiming", "Maus-Zielen"}, {"Mouse and gamepad together", "Maus und Gamepad zusammen"}, {"The gamepad (right stick, gyro) no longer releases the mouse. Both can aim at the same time.", "Das Gamepad (rechter Stick, Gyro) gibt die Maus nicht mehr frei. Beide können gleichzeitig zielen."}, {"Sensitivity", "Empfindlichkeit"}, {"Zoom sensitivity", "Zoom-Empfindlichkeit"},
			{"Invert vertical", "Oben/unten vertauscht"}, {"Big MapMaker memory", "Großer MapMaker-Speicher"}, {"Four times the MapMaker budget and the extra arcade maps that need it. Off = original memory layout. Restart needed.", "Vierfaches MapMaker-Budget und die zusätzlichen Arcade-Karten, die es brauchen. Aus = originale Speicheraufteilung. Neustart nötig."}, {"Weak PC", "Schwacher PC"}, {"Original resolution without extra filters: for older PCs, laptops and onboard graphics.", "Originalauflösung ohne Zusatzfilter: für ältere PCs, Laptops und Onboard-Grafik."}, {"Steady crosshair (no aim sway)", "Ruhiges Fadenkreuz (kein Wackeln beim Zielen)"}, {"Off = the original sway while aiming. On: the crosshair stays in the centre and shots go there.", "Aus = das originale Wackeln beim Zielen. An: das Fadenkreuz bleibt in der Mitte und die Schüsse gehen dorthin."}, {"Field of view", "Sichtfeld"}, {"Above 75: experimental in story levels, some walls or rocks can be missing at the screen edges.", "Ueber 75: in Story-Levels experimentell, am Bildrand koennen Waende oder Felsen fehlen."}, {"60 (original)", "60 (Original)"}, {"60 = original. Aiming and scopes keep the zoom of the weapon.", "60 = Original. Zielen und Zielfernrohr behalten den Zoom der Waffe."}, {"Field of view: 60 (original). The slider comes back in a later update.", "Sichtfeld: 60 (Original). Der Regler kommt in einem spaeteren Update zurueck."}, {"Infinite health", "Unendlich Leben"}, {"Infinite armor", "Unendlich Ruestung"}, {"Infinite ammo", "Unendlich Munition"}, {"Cheats for single player and split screen. Off in Online+ and in online matches.", "Cheats fuer Einzelspieler und Splitscreen. Aus in Online+ und in Online-Partien."}, {"Auto-aim (pulls the aim to enemies, like on the PS2)", "Zielhilfe (zieht das Ziel zu Gegnern, wie auf der PS2)"}, {"Always hold aim mode (original crosshair, slower walking)", "Zielmodus immer halten (Original-Fadenkreuz, langsameres Laufen)"}, {"Crosshair", "Fadenkreuz"}, {"Crosshair always on (classic controls, hip fire)", "Fadenkreuz immer an (klassische Steuerung, aus der Hüfte)"}, {"Shows the crosshair in the centre also when not aiming. Off = as on the PS2.", "Zeigt das Fadenkreuz auch ohne Zielen in der Mitte. Aus = wie auf der PS2."}, {"Sniper scope", "Zielfernrohr"}, {"Impact effects (Online+)", "Treffer-Effekte (Online+)"}, {"Extra feedback on top of the original game. Off = the game exactly as on the PS2.", "Zusaetzliches Feedback zum Originalspiel. Aus = das Spiel genau wie auf der PS2."}, {"Hit and kill markers", "Treffer- und Kill-Marker"}, {"Play online", "Online spielen"}, {"Open server browser", "Serverbrowser oeffnen"}, {"Join a server, then pick Network Game in the game.", "Server beitreten, dann im Spiel Netzwerkspiel waehlen."}, {"Online play is not available in this start mode.", "Online-Spiel ist in diesem Startmodus nicht verfuegbar."}, {"Effects", "Effekte"}, {"BOT MATCH", "BOT-MATCH"}, {"* = has to be unlocked in the game first (Arcade League / Challenge).", "* = muss erst im Spiel freigeschaltet werden (Arcade-Liga / Challenge)."}, {"Mode", "Modus"}, {"Map", "Karte"}, {"START BOT MATCH", "BOT-MATCH STARTEN"}, {"Jump straight into a match against bots. Pick a mode and a map, the game sets everything up for you.", "Direkt in ein Match gegen Bots. Modus und Karte waehlen, das Spiel stellt alles fuer dich ein."}, {"Don't touch the controller for a few seconds while the menus run.", "Ein paar Sekunden nichts druecken, waehrend die Menues durchlaufen."}, {"Opponents", "Gegner"}, {"Next rank:", "Naechster Rang:"}, {"Recoil punch when firing", "Rueckstoss beim Schiessen"}, {"Multi-kill and streak announcer", "Ansager fuer Multikills und Serien"}, {"Red screen edge when hit", "Roter Bildschirmrand bei Treffern"}, {"PLAY ONLINE", "ONLINE SPIELEN"}, {"PROFILE & STATS", "PROFIL & STATS"}, {"SETTINGS", "EINSTELLUNGEN"}, {"Total XP", "XP gesamt"}, {"XP to next level", "XP bis zum naechsten Level"}, {"  Back to main menu  ", "  Zurueck zum Hauptmenue  "}, {"All other settings: F1 during the game.", "Alle weiteren Einstellungen: F1 im Spiel."}, {"TimeSplitters 2 Online+ - online play, progression and extra impact.", "TimeSplitters 2 Online+ - Online-Spiel, Fortschritt und mehr Wucht."}, {"Hit and kill sounds", "Treffer- und Kill-Sound"}, {"Progress", "Fortschritt"}, {"Kills", "Abschuesse"}, {"Hits", "Treffer"}, {"Hit +10 XP, kill +100 XP. Saved locally; online servers will track it later.", "Treffer +10 XP, Abschuss +100 XP. Lokal gespeichert; Online-Server zaehlen spaeter mit."}, {"Camera kick when hit", "Kamerastoss bei Treffern"}, {"Look up/down limit", "Blick hoch/runter bis"},
			{"Click into the game to capture the mouse, F1 (menu) releases it.", "Klick ins Spiel faengt die Maus, F1 (Menue) gibt sie wieder frei."},
			{"Key bindings", "Tastenbelegung"}, {"Click a field, then press a key or mouse button. Delete clears, ESC cancels.", "Feld anklicken, dann Taste oder Maustaste druecken. Entf leert, ESC bricht ab."},
			{"Action", "Aktion"}, {"Primary", "Taste 1"}, {"Secondary", "Taste 2"}, {"... press a key ...", "... Taste druecken ..."}, {"Reset to defaults", "Standardbelegung"},
			{"HD text (own re-typesetting for text pages without a pack)", "HD-Text (eigener Neusatz fuer Textseiten ohne Paket)"},
			{"Texture packs (PCSX2 format)", "Texturpakete (PCSX2-Format)"}, {"no packs found", "keine Pakete gefunden"},
			{"New packs: put the archive into the project's 'texturpakete' folder, %s imports it.", "Neue Pakete: Archiv in den Ordner 'texturpakete' des Projekts legen, %s importiert es."},
			{"Or extracted to %s/<name>/", "Oder entpackt nach %s/<Name>/"}, {"Apply and reload textures", "Uebernehmen und Texturen neu laden"}, {"Reload textures", "Texturen neu laden"},
			{"%u files active", "%u Dateien aktiv"}, {"Large packs are preloaded into video memory (short pause).", "Grosse Pakete werden vorab in den Grafikspeicher geladen (kurze Pause)."},
			{"A backup copy of the save data is made at every start.", "Bei jedem Start wird automatisch eine Sicherungskopie angelegt."},
			{"Memory card: not set", "Speicherkarte: nicht gesetzt"}, {"Memory card: ", "Speicherkarte: "}, {" (still empty)", " (noch leer)"}, {"\nLast saved: ", "\nZuletzt gespeichert: "},
			{"  Back to game  ", "  Weiterspielen  "}, {"  Quit game  ", "  Spiel beenden  "},
			{"F1 / Guide: menu   F7: free camera   F8: record video   F9: FPS   F10: turbo   F11 or Alt+Enter: fullscreen   F12: screenshot", "F1 / Guide: Menue   F7: freie Kamera   F8: Video aufnehmen   F9: FPS   F10: Turbo   F11 oder Alt+Enter: Vollbild   F12: Screenshot"},
			{"Menu: F1   |   Gamepad: Select + Start (or Guide)", "Menue: F1   |   Gamepad: Select + Start (oder Guide)"},
			// Online co-op lobby (Online+ hub)
			{"ONLINE CO-OP", "ONLINE-KOOP"}, {"Online Co-op", "Online-Koop"}, {"Map Vote", "Kartenabstimmung"}, {"On", "An"}, {"Off", "Aus"}, {"VOTE FOR THE NEXT MATCH", "STIMMT FUER DAS NAECHSTE MATCH AB"}, {"PLAYERS", "SPIELER"}, {"Character", "Charakter"}, {"MATCH STARTING", "MATCH STARTET"}, {"ONLINE LOBBY", "ONLINE-LOBBY"}, {"FIND A LOBBY", "LOBBY FINDEN"}, {"is the Party Leader", "ist Party-Leiter"},
			{"STARTING IN:", "START IN:"}, {"SECONDS", "SEKUNDEN"}, {"READY:", "BEREIT:"}, {"PLAYERS:", "SPIELER:"}, {"ARCADE ONLINE", "ARCADE ONLINE"}, {"THE STORY", "DIE STORY"},
			{"Cortez and Hart, all ten missions", "Cortez und Hart, alle zehn Missionen"}, {"players max", "Spieler max."}, {"Story Co-op, mission picked in game", "Story-Koop, Mission wird im Spiel gewaehlt"}, {"on", "auf"},
			{"Go Online", "Online gehen"}, {"Connecting ...", "Verbinde ..."}, {"Create Lobby", "Lobby erstellen"}, {"Join", "Beitreten"}, {"No open lobby yet. Create one and invite a friend.", "Noch keine offene Lobby. Erstelle eine und lade einen Freund ein."},
			{"Start Co-op", "Koop starten"}, {"Start Match", "Match starten"}, {"Change Mode", "Modus"}, {"Change Map", "Karte"}, {"Ready", "Bereit"}, {"Not Ready", "Nicht bereit"}, {"Leave Lobby", "Lobby verlassen"},
			{"players", "Spieler"}, {"Open slot", "Freier Platz"}, {"HOW IT WORKS", "SO GEHT'S"}, {"Story co-op and arcade online", "Story-Koop und Arcade online"},
			{"Create a lobby or join one from the list.", "Lobby erstellen oder einer aus der Liste beitreten."}, {"Story Co-op: two players, Cortez and Hart.", "Story-Koop: zwei Spieler, Cortez und Hart."},
			{"Arcade: Deathmatch, Capture the Bag and more, up to 8.", "Arcade: Deathmatch, Capture the Bag und mehr, bis 8 Spieler."}, {"Everyone plays on his own PC, no port forwarding.", "Jeder spielt am eigenen PC, keine Portfreigabe."}, {"WAITING FOR PLAYER", "WARTE AUF SPIELER"}, {"Lobby created", "Lobby erstellt"}, {" joined the lobby", " ist beigetreten"}, {" left", " hat die Lobby verlassen"}, {" lost connection", " hat die Verbindung verloren"},
			{"Player 2 joined, waiting for ready", "Spieler 2 ist da, warte auf Bereit"}, {"Everyone is ready, start the co-op!", "Alle bereit, Koop starten!"}, {"In the lobby, press Ready when you are set", "In der Lobby, druecke Bereit, wenn du so weit bist"}, {"STORY CO-OP ONLINE", "STORY-KOOP ONLINE"}, {"Play the whole story together over the internet. Player 1 is Cortez, player 2 is Hart.", "Spielt die ganze Story zusammen uebers Internet. Spieler 1 ist Cortez, Spieler 2 ist Hart."},
			{"GO ONLINE", "ONLINE GEHEN"}, {"CONNECTING...", "VERBINDE..."}, {"Uses the server you picked under PLAY ONLINE. No port forwarding needed.", "Nutzt den Server, den du unter ONLINE SPIELEN gewaehlt hast. Keine Portfreigabe noetig."},
			{"CREATE LOBBY", "LOBBY ERSTELLEN"}, {"Open lobbies", "Offene Lobbys"}, {"No open lobby on this server yet. Create one and invite a friend.", "Noch keine offene Lobby auf diesem Server. Erstelle eine und lade einen Freund ein."},
			{"JOIN", "BEITRETEN"}, {"STARTING IN", "START IN"}, {"The game restarts in co-op mode on both PCs. Don't touch anything.", "Das Spiel startet auf beiden PCs im Koop-Modus neu. Nichts druecken."},
			{"START CO-OP", "KOOP STARTEN"}, {"READY", "BEREIT"}, {"NOT READY", "NICHT BEREIT"}, {"LEAVE", "VERLASSEN"}, {"Chat", "Chat"}, {"Send", "Senden"},
			{"Start unlocks when player 2 is ready.", "Start geht, sobald Spieler 2 bereit ist."}, {"Connecting to the server", "Verbinde mit dem Server"}, {"Lobby open, waiting for player 2", "Lobby offen, warte auf Spieler 2"},
			{"The host closed the lobby", "Der Host hat die Lobby geschlossen"}, {"The lobby is full", "Die Lobby ist voll"}, {"Starting online co-op", "Online-Koop startet"}, {"Everyone has to be ready", "Alle muessen bereit sein"},
			{"Server not reachable (pick one under Play Online)", "Server nicht erreichbar (unter Online spielen einen waehlen)"}, {"Connection to the server lost", "Verbindung zum Server verloren"},
			// Online
			{"Play online", "Online spielen"}, {"Pick a server and connect. Then confirm \"TS2 Online\" in the game: Start Game hosts, Join Game lists the games on the server.", "Server waehlen und Verbinden. Dann im Spiel \"TS2 Online\" bestaetigen: Start Game hostet, Join Game zeigt die Spiele auf dem Server."},
			{"Player name", "Spielername"}, {"(none)", "(keiner)"}, {"Searching ...", "Suche ..."}, {"Refresh", "Aktualisieren"}, {"not full", "nicht voll"},
			{"no password", "ohne Passwort"}, {"favourites only", "nur Favoriten"}, {"Server", "Server"}, {"Players", "Spieler"}, {"Ping", "Ping"}, {"PW", "PW"},
			{"Message", "Nachricht"}, {" (no answer)", " (keine Antwort)"}, {"  (other version)", "  (andere Version)"}, {"yes", "ja"}, {"  Connect  ", "  Verbinden  "},
			{"address (host:port)", "Adresse (host:port)"}, {"Connect to address", "Direkt verbinden"}, {"Add favourite", "Als Favorit"},
			{"Host your own: ts2-server (see server/ in the project). Permanent listing: server/servers.txt.", "Eigenen Server hosten: ts2-server (siehe server/ im Projekt). Dauerhaft in die Liste: server/servers.txt."},
			{"Selected: ", "Ausgewaehlt: "}, {" - now confirm \"TS2 Online\" in the game", " - jetzt im Spiel \"TS2 Online\" bestaetigen"},
			{"Password", "Passwort"}, {"Password for %s", "Passwort fuer %s"}, {"Cancel", "Abbrechen"},
			// Aktionen
			{"Forward", "Vorwaerts"}, {"Backward", "Rueckwaerts"}, {"Strafe left", "Seitwaerts links"}, {"Strafe right", "Seitwaerts rechts"},
			{"Fire (R2)", "Feuer (R2)"}, {"Secondary fire (R1)", "Zweitfeuer (R1)"}, {"Zoom (hold)", "Zoom (halten)"}, {"Use / action (Cross)", "Benutzen / Aktion (Kreuz)"},
			{"Reload (Triangle)", "Nachladen (Dreieck)"}, {"Crouch (L1)", "Ducken (L1)"}, {"Aim mode (L2)", "Zielmodus (L2)"},
			{"Next weapon (D-pad right)", "Naechste Waffe (Steuerkreuz rechts)"}, {"Previous weapon (D-pad left)", "Vorige Waffe (Steuerkreuz links)"},
			{"Zoom in (D-pad up)", "Heranzoomen (Steuerkreuz hoch)"}, {"Zoom out (D-pad down)", "Wegzoomen (Steuerkreuz runter)"},
			{"Circle", "Kreis"}, {"Square", "Quadrat"}, {"Start (pause / game menu)", "Start (Pause / Spielmenue)"}, {"Select", "Select"},
			{"Look up (right stick)", "Umsehen hoch (rechter Stick)"}, {"Look down", "Umsehen runter"}, {"Look left", "Umsehen links"}, {"Look right", "Umsehen rechts"},
			// Keys
			{"Mouse left", "Maus links"}, {"Mouse middle", "Maus Mitte"}, {"Mouse right", "Maus rechts"}, {"Wheel up", "Mausrad hoch"}, {"Wheel down", "Mausrad runter"},
			{"Mouse side 1", "Maus Seite 1"}, {"Mouse side 2", "Maus Seite 2"}, {"Mouse button {}", "Maustaste {}"}, {"Space", "Leertaste"}, {"Backspace", "Rueck"},
			{"Tab", "Tab"}, {"Enter", "Enter"}, {"Left", "Pfeil links"}, {"Up", "Pfeil hoch"}, {"Right", "Pfeil rechts"}, {"Down", "Pfeil runter"},
			{"Left Shift", "Shift links"}, {"Right Shift", "Shift rechts"}, {"Left Ctrl", "Strg links"}, {"Right Ctrl", "Strg rechts"}, {"Left Alt", "Alt links"}, {"Right Alt", "Alt rechts"},
			{"Caps Lock", "Feststell"}, {"Numpad Enter", "Enter (Ziffernblock)"}, {"Home", "Pos1"}, {"Page Up", "Bild hoch"}, {"Page Down", "Bild runter"}, {"End", "Ende"},
			{"Insert", "Einfg"}, {"Delete", "Entf"}, {"Esc", "Esc"}, {"Print", "Druck"}, {"Numpad +", "+ (Ziffernblock)"}, {"Numpad -", "- (Ziffernblock)"},
			{"Numpad *", "* (Ziffernblock)"}, {"Numpad /", "/ (Ziffernblock)"}, {"Numpad ,", ", (Ziffernblock)"}, {"Numpad {}", "{} (Ziffernblock)"}, {"Key 0x{:x}", "Taste 0x{:x}"},
		};
		const auto it = de.find(en);
		return it == de.end() ? en : it->second;
	}
	// ---- Free bindings: actions and their keys (keyboard = KeySym, mouse = kMaus + button) ----
	constexpr int kMaus = 0x10000000;  // + 1 links, 2 Mitte, 3 rechts, 4 Rad hoch, 5 Rad runter, 8/9 Seitentasten
	enum Wirkung : int { W_TASTE = 0, W_STICK = 1, W_ZOOM = 2 };
	struct Aktion { const char* name; int wirkung; unsigned wert; int std1, std2; };
	// PS2 bits as in libpad (1 = pressed): SEL 0x1, L3 0x2, R3 0x4, START 0x8, UP 0x10, RIGHT 0x20, DOWN 0x40,
	// LINKS 0x80, L2 0x100, R2 0x200, L1 0x400, R1 0x800, DREIECK 0x1000, KREIS 0x2000, KREUZ 0x4000, QUADRAT 0x8000.
	// Stick bits: 0-3 left stick (up down left right), 4-7 right stick. Default = TS2 PS2 layout for mouse + keyboard.
	static const Aktion kAktionen[] = {
		{"Forward", W_STICK, 1, 'w', 0}, {"Backward", W_STICK, 2, 's', 0},
		{"Strafe left", W_STICK, 4, 'a', 0}, {"Strafe right", W_STICK, 8, 'd', 0},
		{"Fire (R2)", W_TASTE, 0x0200, kMaus + 1, 0}, {"Secondary fire (R1)", W_TASTE, 0x0800, kMaus + 2, 'q'},
		{"Zoom (hold)", W_ZOOM, 0, kMaus + 3, 0},
		{"Use / action (Cross)", W_TASTE, 0x4000, 'e', ' '},
		{"Reload (Triangle)", W_TASTE, 0x1000, 'r', 0},
		{"Crouch (L1)", W_TASTE, 0x0400, 'c', 0xffe3},
		{"Aim mode (L2)", W_TASTE, 0x0100, 0xffe1, 0},
		{"Next weapon (D-pad right)", W_TASTE, 0x0020, kMaus + 4, 0xff53}, {"Previous weapon (D-pad left)", W_TASTE, 0x0080, kMaus + 5, 0xff51},
		{"Zoom in (D-pad up)", W_TASTE, 0x0010, 0xff52, 0}, {"Zoom out (D-pad down)", W_TASTE, 0x0040, 0xff54, 0},
		{"Circle", W_TASTE, 0x2000, 'x', 0xff08}, {"Square", W_TASTE, 0x8000, 'f', 0},
		{"Start (pause / game menu)", W_TASTE, 0x0008, 0xff0d, 'p'}, {"Select", W_TASTE, 0x0001, 0xff09, 0},
		{"L3", W_TASTE, 0x0002, 0xffe9, 0}, {"R3", W_TASTE, 0x0004, 'g', 0},
		{"Look up (right stick)", W_STICK, 16, 'i', 0}, {"Look down", W_STICK, 32, 'k', 0},
		{"Look left", W_STICK, 64, 'j', 0}, {"Look right", W_STICK, 128, 'l', 0},
	};
	constexpr int kBelegungVersion = 2; // increase when the default bindings change: saved older bindings are then replaced
	constexpr int kAnzAktionen = static_cast<int>(sizeof(kAktionen) / sizeof(kAktionen[0]));
	inline std::string tastenName(int c)
	{
		if (c == 0) return "-";
		if (c >= kMaus)
		{
			switch (c - kMaus) { case 1: return tr("Mouse left"); case 2: return tr("Mouse middle"); case 3: return tr("Mouse right");
				case 4: return tr("Wheel up"); case 5: return tr("Wheel down"); case 8: return tr("Mouse side 1"); case 9: return tr("Mouse side 2");
				default: return fmt::format(fmt::runtime(tr("Mouse button {}")), c - kMaus); }
		}
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return std::string(1, static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c));
		switch (c)
		{
			case ' ': return tr("Space"); case 0xff08: return tr("Backspace"); case 0xff09: return tr("Tab"); case 0xff0d: return tr("Enter");
			case 0xff51: return tr("Left"); case 0xff52: return tr("Up"); case 0xff53: return tr("Right"); case 0xff54: return tr("Down");
			case 0xffe1: return tr("Left Shift"); case 0xffe2: return tr("Right Shift"); case 0xffe3: return tr("Left Ctrl"); case 0xffe4: return tr("Right Ctrl");
			case 0xffe9: return tr("Left Alt"); case 0xffea: return tr("Right Alt"); case 0xffe5: return tr("Caps Lock"); case 0xff8d: return tr("Numpad Enter");
			case 0xff50: return tr("Home"); case 0xff55: return tr("Page Up"); case 0xff56: return tr("Page Down"); case 0xff57: return tr("End");
			case 0xff63: return tr("Insert"); case 0xffff: return tr("Delete"); case 0xff1b: return tr("Esc"); case 0xff61: return tr("Print");
			case 0xffab: return tr("Numpad +"); case 0xffad: return tr("Numpad -"); case 0xffaa: return tr("Numpad *");
			case 0xffaf: return tr("Numpad /"); case 0xffae: return tr("Numpad ,");
			default: break;
		}
		if (c >= 0xffbe && c <= 0xffc9) return fmt::format("F{}", c - 0xffbe + 1);
		if (c >= 0xffb0 && c <= 0xffb9) return fmt::format(fmt::runtime(tr("Numpad {}")), c - 0xffb0);
		if (c >= 0x21 && c < 0x7f) return std::string(1, static_cast<char>(c));
		if (c >= 0xa1 && c < 0x100) // Latin-1 (umlauts, ß etc.) as UTF-8
		{
			std::string u; u += static_cast<char>(0xC0 | (c >> 6)); u += static_cast<char>(0x80 | (c & 0x3F)); return u;
		}
		return fmt::format(fmt::runtime(tr("Key 0x{:x}")), c);
	}

	// Crystal Cut (TS2): restored content, every piece with its own switch, all off by default (1:1 original). The keys are the ones the port
	// reads (ts2Opt in ts2_override.cpp); same spelling in both settings file languages.
	// 6 Dec: three groups in the menu (user): 0 = restored content from the disc, 1 = game mode changes, 2 = game extensions of the port
	struct CcOpt { const char* key; const char* name; const char* info; bool neustart; int gruppe; };
	static constexpr CcOpt kCc[] = {
		{"more_arcade_maps", "More arcade maps", "Chicago, Atom Smasher, NeoTokyo, Spacestation and Robot Factory join the arcade map list.", true, 0},
		{"planet_x_arcade", "Planet X in arcade", "Planet X can be played in Deathmatch modes.", true, 0},
		{"chicago_spawns", "Chicago spawn points", "Chicago uses the 19 spawn points of its story setup in arcade.", true, 0},
		{"arcade_starts", "Spawn points on restored maps", "Planet X, Atom Smasher, NeoTokyo, Spacestation and Robot Factory get the spawn points of their story setup in arcade, so players no longer all start at the same spot. Not set = on together with More arcade maps.", true, 0},
		{"more_characters", "More characters", "25 extra characters in the character select, John Vattic included.", true, 0},
		{"restored_names", "Restored names", "Cut characters and items get their proper names.", true, 0},
		{"more_modes", "More modes", "One on One, plus Dam and Wild West in Flame Tag and Virus.", true, 1},
		{"thief_teams", "Thief with teams", "Thief can be played with or without teams.", true, 1},
		{"virus_until_all", "Virus until all are infected", "A Virus round only ends when every player is infected, not at the last survivor.", true, 1},
		{"skating", "Skating cheat", "The cut Skating cheat can be unlocked again.", true, 0},
		{"gothic_tileset", "Gothic tile set", "The cut Gothic tile set in the MapMaker.", false, 0},
		{"deagle_texture", "Desert Eagle texture", "Levels without the Desert Eagle texture get it delivered, no more white gun.", true, 2},
		{"story_enemies", "Cut story enemies", "Lean Molly and Ample Sally in Wild West, Marco the Snitch and the Reaper Splitter in Notre Dame.", true, 0},
		{"mapmaker_story_coop", "MapMaker Story co-op", "MapMaker story maps are played by every connected controller (2 to 4 players). One controller = solo.", false, 2},
	};
	static constexpr int kAnzCc = static_cast<int>(sizeof(kCc) / sizeof(kCc[0]));
	struct Cfg
	{
		int autoMax = 0;         // learned upper limit of the auto resolution (frame rate guard, kept between sessions; 0 = none)
#if defined(__ANDROID__)
		// Android (5 Dec, AYN Thor / Snapdragon 8 Gen 2): 2x holds 60 fps in the level, 3x drops to 54-58 (GPU readbacks).
		int upscale = 2, aspect = 0,
#else
		int upscale = 9 /* auto: fits the screen, steps down when the PC cannot hold the frame rate */, aspect = 0,
#endif
			cas = 1, casSharp = 25, tv = 0, filter = 2, aniso = 16, dither = 2;   /* dither 2 = PCSX2 default "Unscaled" (kb/03, 3 Dec): no grid at high resolution, as the original */
		int sbB = 50, sbC = 50, sbS = 50, rumblePct = 100, hz = 50, volume = 100, camBlur = 0, nachzieh = 0, reizarm = 100, lebensbogen = 100, muendung = 100, explosion = 100, weichSchnitt = 0, mmHilfe = 1;   // camBlur: haze overlay (off = clear picture)
		bool fxaa = false, shadeboost = false, fullscreen = false, showFps = false, rumble = true, vsync = false, startMenu = false;   // start menu: the launcher already did the setup
		int tri = 2;             // Trilinear filtering: 0 automatic (PCSX2 default), 1 as PS2, 2 forced (uses the mipmaps of replacement textures)
		int eigenR = 1;          // own renderer (10 Dec: the only renderer); 0 only through klassische_grafik=1 (hidden fallback: PCSX2 draws)
		int kanten = 0;          // own renderer: anti-aliasing 0 off, 4, 8 (MSAA, sample 0 stays the exact GS picture)
		int fensterHz = 60;      // own renderer: pictures per second in the window (60 = like the PS2, 120/144/165/240 with in-between frames)
		int zwischen = 0;        // in-between frames: 0 off, 1 interpolate (smoothest, one frame later), 2 extrapolate (no added delay); 22 Dec 2026: three values, the start scripts always read 0 as off
		int fsr = 0;             // own renderer: AMD FSR 1 upscaling of the PS2 picture, 0 off, 2 or 3 times
		int api = 0;             // own renderer: 0 OpenGL, 1 Vulkan (grafik_api / renderer_api)
		int scale = ps2xAufSteamDeck() ? 1 : 2;   // own renderer: real internal resolution (eigene_aufloesung / render_scale); 14 Dec: default 2x on a PC, 1x on the Steam Deck
		int fx = 2;              // Effects: 0 off, 1 original-plus, 2 clear, 3 cinematic - applies on the next start; 14 Dec: default clear (the own renderer applies it itself)
		bool hdText = true;      // Re-typeset text pages (TeX Gyre), takes precedence over packs
		bool mausMitPad = false; // mouse and gamepad together (issues #20/#25): aiming with the right stick or gyro does not release the captured mouse
		bool showInput = false;  // Input display top left (debug), separate from the FPS display
		int lang = -1;           // Menuesprache: -1 automatisch, 0 English, 1 Deutsch
		bool maus = !ps2xAufSteamDeck(); // Mouse aiming: a click into the game window captures the mouse (ESC/F1 releases it); Steam Deck: off
		int mausSens = 30;       // Empfindlichkeit in Zehntel (1.0-10.0)
		bool mausInvert = false; // Mouse: up/down inverted
		bool mausZielmodus = false; // Mouse aiming: hold aim mode (L2) permanently - slows walking (~16 %), so off; zooming holds it by itself
		int zoomSens = 50;       // sensitivity while zooming in % of the normal one
		int scope = 0;          // sniper/zoom smear: 0 original (default), 2 extra clear; old 1 is read as 0
		int impact = 0;         // Online+ impact effects (taken out 3 Dec, user decision; kept for TS2_IMPACT=1 tests) (hit/kill markers, damage kick); only in the Online+ edition
		int impactKick = 50;    // damage camera kick 0..100
		int impactMarker = 1;   // hit markers on/off (with impact on)
		int impactSound = 1;    // hit/kill sound on/off
		int erfolgKlang = 1;    // achievement popup sound: 0 off, 1 chime, 2 retro, 3 soft
		int impactRecoil = 40;  // recoil punch on own shots 0..100 (springs back)
		int impactAnsage = 1;   // multi-kill / streak announcer
		int impactRand = 1;     // red screen edge when hit
		int fadenkreuz = 0;      // own crosshair when playing with the mouse: 0 cross, 1 dot, 2 circle, 3 off
		int fadenkreuzImmer = 0; // issue #54: the same crosshair also in hip fire with classic gamepad controls (0 = off, as on the PS2)
		int padSens = 100;       // TS2 modern gamepad aiming: turn speed in percent
		int touchLook = 100;     // Android: swipe look speed in percent
		int gyro = 100;          // Android: gyro aiming strength in percent, 0 = off
		int fov = 60;            // TS2: field of view of the normal first-person view in degrees (60 = original; aiming and scopes keep their zoom)
		int cheatHealth = 0, cheatArmor = 0, cheatAmmo = 0; // TS2 single player helpers: infinite health / armor / reserve ammo (off by default, never in Online+)
		int autoAim = 0;         // TS2 mouse aiming: keep the game's auto-aim (pulls the aim to enemies); off = shots go to the crosshair
		int ruhigZiel = 0;       // TS2 mouse / modern pad aiming: steady crosshair, no aim sway (issue #35, port reads it as option 45)
		int padModern = 0;       // TS2: modern gamepad aiming (right stick turns the view, crosshair fixed in the centre)
		int unlockAll = 0;       // TS2: everything unlocked while the option is on (levels, characters, cheats)
		int leichtPlus = 0;      // TS2: Extended Easy Mode (off by default = 1:1 original), full levels on Easy (port reads it as option 44)
		int fruehStimmen = 0;    // TS2: earlier voice takes (restored, off by default) found on the disc (Louie Bignose), port reads it as option 43
		int cc[16] = {};   // Crystal Cut options (kCc), 1 = on; all off by default = 1:1 original
		int mmGross = 0;         // TS2: big MapMaker memory (key mapmaker_big_budget), off = original heap
		int mmGegner = 0;        // TS2: MapMaker enemy spawn limit (0 = game value 10), the port reads mapmaker_spawns from the settings file
		int nickMax = 40;        // Mouse: how far up/down you can look (degrees, original 40)
		int menuTaste = 0;       // Menu key besides F1 (user 19 Nov: ESC is "back" for most players): 0 F1 only, 1 ESC, 2 F2, 3 F3, 4 F4, 5 ^ / `
		int bel[32][2] = {};     // bindings per action (2 keys), defaults in kAktionen
		int belVersion = 0;      // version of the saved bindings (0 = none saved)
		Cfg() { for (int i = 0; i < kAnzAktionen; ++i) { bel[i][0] = kAktionen[i].std1; bel[i][1] = kAktionen[i].std2; } belVersion = kBelegungVersion; }
		std::string onlineServer, onlineName, onlinePw, onlineFavs; // Online (TS2): gewaehlter Server, Spielername, Passwort, Favoriten (Komma)
		std::string packs = "*"; // aktive Texturpakete ("*" = alle vorhandenen, Voreinstellung) (Ordnernamen in texturquellen/, durch Komma, Reihenfolge = Prioritaet)
	};
	std::mutex m;
	Cfg cfg;
	std::atomic<double> applyAt{0.0}; // time (ImGui time) from which changed settings are applied

	std::string dir()
	{
#ifdef _WIN32
		const char* xdg = std::getenv("APPDATA");
		const char* home = std::getenv("USERPROFILE");
#else
		const char* xdg = std::getenv("XDG_CONFIG_HOME");
		const char* home = std::getenv("HOME");
#endif
		std::string d = (xdg && *xdg) ? std::string(xdg) : std::string(home ? home : "/tmp") + "/.config";
		d += "/"; d += cfgName();
		ps2x_mkdir(d.c_str(), 0755);
		return d;
	}
	bool cfgEnglish();
	std::string iniPath()
	{
		// PS2XGS_CFG=<Datei>: andere Einstellungsdatei (Vergleichsbilder in Testlaeufen)
		if (const char* c = std::getenv("PS2XGS_CFG"); c && *c)
			return c;
		return dir() + (cfgEnglish() ? "/settings.ini" : "/einstellungen.ini");
	}
	// PS2XGS_CFG_EN=1 (TS2 packages): settings file settings.ini with English keys. Both spellings are always read;
	// if settings.ini is missing, the old einstellungen.ini is taken over once.
	bool cfgEnglish() { const char* e = std::getenv("PS2XGS_CFG_EN"); return e && *e == '1'; }
	static constexpr const char* kKeyMap[][2] = {
		{"aufloesung", "resolution"}, {"aufloesung_auto_max", "resolution_auto_max"}, {"bildformat", "aspect"}, {"cas_staerke", "cas_strength"}, {"farbe", "color_adjust"},
		{"helligkeit", "brightness"}, {"kontrast", "contrast"}, {"saettigung", "saturation"}, {"texturfilter", "texture_filter"},
		{"anisotrop", "anisotropic"}, {"vollbild", "fullscreen"}, {"fps_anzeige", "show_fps"}, {"vibration_staerke", "vibration_strength"},
		{"startmenue", "start_menu"}, {"bildrate", "refresh_rate"}, {"lautstaerke", "volume"}, {"kamera_unschaerfe", "camera_blur"}, {"treffer_toenung", "hit_tint"}, {"lebensbogen", "health_arc"}, {"explosionen", "explosions"}, {"muendungsfeuer", "muzzle_flash"}, {"mapmaker_tastenhilfe", "mapmaker_key_help"}, {"weiche_schnitte", "soft_cuts"},
		{"nachzieheffekt", "motion_trail"}, {"maus_zielen", "mouse_aim"}, {"maus_empfindlichkeit", "mouse_sensitivity"},
		{"maus_invertiert", "mouse_invert"}, {"maus_zielmodus_dauer", "aim_mode_hold"}, {"sprache", "language"},
		{"eingabeanzeige", "show_input"}, {"maus_mit_pad", "mouse_with_gamepad"}, {"zoom_empfindlichkeit", "zoom_sensitivity"}, {"belegung_version", "bindings_version"},
		{"klassische_grafik", "classic_graphics"}, {"kantenglaettung", "anti_aliasing"}, {"fenster_hz", "display_rate"}, {"zwischenbilder", "frame_generation"}, {"grafik_api", "renderer_api"}, {"eigene_aufloesung", "render_scale"},
		{"effekte", "effects"}, {"alles_frei", "unlock_all"}, {"leicht_plus", "extended_easy"}, {"fruehere_stimmen", "earlier_voices"}, {"mapmaker_gegner", "mapmaker_spawns"}, {"menue_taste", "menu_key"}, {"pad_modern", "modern_gamepad_aim"}, {"pad_tempo", "gamepad_aim_speed"}, {"auto_ziel", "auto_aim"}, {"ruhiges_fadenkreuz", "steady_crosshair"}, {"leben_unendlich", "infinite_health"}, {"ruestung_unendlich", "infinite_armor"}, {"munition_unendlich", "infinite_ammo"}, {"sichtfeld", "field_of_view"}, {"fadenkreuz", "crosshair"}, {"fadenkreuz_immer", "crosshair_always"}, {"zielfernrohr", "scope"}, {"online_plus_effekte", "impact_effects"}, {"schaden_stoss", "damage_kick"}, {"treffermarker", "hit_markers"}, {"treffer_klang", "hit_sound"}, {"erfolg_klang", "achievement_sound"}, {"blickwinkel_max", "pitch_limit"}, {"texturpakete", "texture_packs"}, {"online_passwort", "online_password"}, {"online_favoriten", "online_favorites"}};
	static constexpr const char* kFxMap[][2] = {{"aus", "off"}, {"klar", "clear"}, {"filmisch", "cinematic"}};
	// Line "key=value": translate the key (and the effects value) to the other language; nachEnglisch=false -> internal (German) names
	std::string cfgZeile(const std::string& line, bool nachEnglisch)
	{
		const auto eq = line.find('=');
		if (eq == std::string::npos || line.empty() || line[0] == '#') return line;
		std::string k = line.substr(0, eq), v = line.substr(eq + 1);
		const int von = nachEnglisch ? 0 : 1, nach = nachEnglisch ? 1 : 0;
		if (k.rfind(nachEnglisch ? "taste_" : "key_", 0) == 0) k = std::string(nachEnglisch ? "key_" : "taste_") + k.substr(nachEnglisch ? 6 : 4);
		else for (const auto& m : kKeyMap) if (k == m[von]) { k = m[nach]; break; }
		if (k == (nachEnglisch ? "effects" : "effekte")) for (const auto& m : kFxMap) if (v == m[von]) { v = m[nach]; break; }
		return k + "=" + v;
	}

	void belegungPruefen();
	void load(float envUpscale)
	{
		std::lock_guard<std::mutex> lk(m);
		(void)envUpscale; // Standard: Remaster-Preset (4x); ein gespeicherter Wert hat Vorrang
#ifdef __linux__
		{
			// Steam Deck (or another Valve device): weaker GPU -> 2x internal (1280x800 screen), FXAA off
			std::ifstream dv("/sys/devices/virtual/dmi/id/board_vendor");
			std::string vend; std::getline(dv, vend);
			const char* sd = std::getenv("SteamDeck");
			if (vend.rfind("Valve", 0) == 0 || (sd && *sd == '1'))
			{
				cfg.upscale = 2; cfg.fxaa = false;
				Console.WriteLn("[ps2xmenu] Steam Deck detected: default 2x internal, FXAA off (the settings file takes precedence)");
			}
		}
#endif
		bool aspektAlt = false, aspektNeu = false; // 1.0.x saved 16:9 as default -> once to "fits any screen" (no bars on 16:10)
		cfg.belVersion = 0; // if the version is not in the file, bindings saved there count as outdated
		std::ifstream f(iniPath());
		if (!f && cfgEnglish() && !std::getenv("PS2XGS_CFG")) { f.clear(); f.open(dir() + "/einstellungen.ini"); }
		std::string line;
		while (std::getline(f, line))
		{
			if (!line.empty() && line.back() == '\r') line.pop_back();
			line = cfgZeile(line, false);
			const auto eq = line.find('=');
			if (eq == std::string::npos || line[0] == '#')
				continue;
			const std::string k = line.substr(0, eq);
			const int v = std::atoi(line.c_str() + eq + 1);
			if (k == "aufloesung") cfg.upscale = std::clamp(v, 1, 9);   // 9 = auto (supersampling)
			else if (k == "aufloesung_auto_max") cfg.autoMax = std::clamp(v, 0, 6);
			else if (k == "bildformat") { cfg.aspect = std::clamp(v, 0, 4); aspektAlt = cfg.aspect == 0; }
			else if (k == "bildformat_v2") aspektNeu = true;
			else if (k == "fxaa") cfg.fxaa = v != 0;
			else if (k == "cas") cfg.cas = std::clamp(v, 0, 2);
			else if (k == "cas_staerke") cfg.casSharp = std::clamp(v, 0, 100);
			else if (k == "dithering") cfg.dither = std::clamp(v, 0, 2);
			else if (k == "tv_shader") cfg.tv = v > 5 ? 0 : std::clamp(v, 0, 5);   // 6 and 7 (RGSS, AGSS) change nothing with the own picture
			else if (k == "farbe") cfg.shadeboost = v != 0;
			else if (k == "helligkeit") cfg.sbB = std::clamp(v, 1, 100);
			else if (k == "kontrast") cfg.sbC = std::clamp(v, 1, 100);
			else if (k == "saettigung") cfg.sbS = std::clamp(v, 1, 100);
			else if (k == "texturfilter") cfg.filter = std::clamp(v, 0, 3);
			else if (k == "anisotrop") cfg.aniso = std::clamp(v, 0, 16);
			else if (k == "klassische_grafik") cfg.eigenR = v != 0 ? 0 : 1;   // (eigener_renderer of older versions is ignored)
			else if (k == "kantenglaettung") cfg.kanten = v >= 8 ? 8 : v >= 4 ? 4 : 0;
			else if (k == "fenster_hz") cfg.fensterHz = std::clamp(v, 60, 360);
			else if (k == "zwischenbilder") cfg.zwischen = std::clamp(v, 0, 2);
			else if (k == "fsr") cfg.fsr = v >= 3 ? 3 : v >= 2 ? 2 : 0;
			else if (k == "grafik_api") cfg.api = line.substr(eq + 1) == "vulkan" ? 1 : 0;
			else if (k == "eigene_aufloesung") cfg.scale = std::clamp(v, 1, 4);
			else if (k == "vollbild") cfg.fullscreen = v != 0;
			else if (k == "fps_anzeige") cfg.showFps = v != 0;
			else if (k == "vibration") cfg.rumble = v != 0;
			else if (k == "vibration_staerke") cfg.rumblePct = std::clamp(v, 0, 100);
			else if (k == "vsync") cfg.vsync = v != 0;
			else if (k == "startmenue") cfg.startMenu = v != 0;
			else if (k == "bildrate") cfg.hz = (v == 60) ? 60 : 50;
			else if (k == "lautstaerke") cfg.volume = std::clamp(v, 0, 200);
			else if (k == "kamera_unschaerfe") cfg.camBlur = v != 0 ? 1 : 0;
			else if (k == "treffer_toenung") cfg.reizarm = std::clamp(v, 0, 100);
			else if (k == "lebensbogen") cfg.lebensbogen = std::clamp(v, 0, 100);
			else if (k == "muendungsfeuer") cfg.muendung = std::clamp(v, 0, 100);   // muzzle flash (low stimulus, 4 Dec)
			else if (k == "explosionen") cfg.explosion = std::clamp(v, 0, 100);   // explosion flash and fireballs (low stimulus, 5 Dec)
			else if (k == "weiche_schnitte") cfg.weichSchnitt = v != 0 ? 1 : 0;
			else if (k == "mapmaker_tastenhilfe") cfg.mmHilfe = v != 0 ? 1 : 0;
			else if (k == "nachzieheffekt") cfg.nachzieh = v != 0 ? 1 : 0;
			else if (k == "hd_text") cfg.hdText = v != 0;
			else if (k == "maus_zielen") cfg.maus = v != 0;
			else if (k == "maus_empfindlichkeit") cfg.mausSens = std::clamp(v, 1, 100);
			else if (k == "maus_invertiert") cfg.mausInvert = v != 0;
			else if (k == "maus_zielmodus_dauer") cfg.mausZielmodus = v != 0; // the old key maus_zielmodus (default on) is ignored on purpose
			else if (k == "sprache") cfg.lang = std::clamp(v, -1, 1);
			else if (k == "eingabeanzeige") cfg.showInput = v != 0;
			else if (k == "maus_mit_pad") cfg.mausMitPad = v != 0;
			else if (k == "zoom_empfindlichkeit") cfg.zoomSens = std::clamp(v, 5, 200);
			else if (k == "fadenkreuz") cfg.fadenkreuz = std::clamp(v, 0, 3);
			else if (k == "fadenkreuz_immer") cfg.fadenkreuzImmer = v != 0 ? 1 : 0;
			else if (k == "zielfernrohr") cfg.scope = v >= 2 ? 2 : 0;
			else if (k == "mapmaker_big_budget") cfg.mmGross = v != 0 ? 1 : 0;
			else if (k == "online_plus_effekte") cfg.impact = 0;   // taken out 3 Dec (user decision): an old "1" in the file no longer switches it on
			else if (k == "schaden_stoss") cfg.impactKick = std::clamp(v, 0, 100);
			else if (k == "treffermarker") cfg.impactMarker = v != 0 ? 1 : 0;
			else if (k == "treffer_klang") cfg.impactSound = v != 0 ? 1 : 0;
			else if (k == "erfolg_klang") cfg.erfolgKlang = std::clamp(v, 0, 3);
			else if (k == "rueckstoss") cfg.impactRecoil = std::clamp(v, 0, 100);
			else if (k == "ansager") cfg.impactAnsage = v != 0 ? 1 : 0;
			else if (k == "schaden_rand") cfg.impactRand = v != 0 ? 1 : 0;
			else if (k == "blickwinkel_max") cfg.nickMax = std::clamp(v, 40, 85);
			else if (k == "menue_taste") cfg.menuTaste = std::clamp(v, 0, 5);
			else if (k == "alles_frei") cfg.unlockAll = v != 0 ? 1 : 0;
			else if (k == "leicht_plus") cfg.leichtPlus = v != 0 ? 1 : 0;
			else if (k == "fruehere_stimmen") cfg.fruehStimmen = v != 0 ? 1 : 0;
			else if (k == "mapmaker_gegner") cfg.mmGegner = std::clamp(v, 0, 1000);
			else if ([&] { for (int i = 0; i < kAnzCc; ++i) if (k == kCc[i].key) { cfg.cc[i] = v != 0 ? 1 : 0; return true; } return false; }()) {}
			else if (k == "pad_modern") cfg.padModern = v != 0 ? 1 : 0;
			else if (k == "pad_tempo") cfg.padSens = std::clamp(v, 20, 300);
			else if (k == "touch_umschauen") cfg.touchLook = std::clamp(v, 20, 300);
			else if (k == "gyro") cfg.gyro = std::clamp(v, 0, 300);
			else if (k == "auto_ziel") cfg.autoAim = v != 0 ? 1 : 0;
			else if (k == "ruhiges_fadenkreuz") cfg.ruhigZiel = v != 0 ? 1 : 0;
			else if (k == "leben_unendlich") cfg.cheatHealth = v != 0 ? 1 : 0;
			else if (k == "ruestung_unendlich") cfg.cheatArmor = v != 0 ? 1 : 0;
			else if (k == "munition_unendlich") cfg.cheatAmmo = v != 0 ? 1 : 0;
			else if (k == "sichtfeld") cfg.fov = std::clamp(v, 60, 120);
			else if (k == "belegung_version") cfg.belVersion = v;
			else if (k.rfind("taste_", 0) == 0)
			{
				const int id = std::atoi(k.c_str() + 6);
				if (id >= 0 && id < kAnzAktionen)
				{
					const std::string val = line.substr(eq + 1);
					const auto komma = val.find(',');
					cfg.bel[id][0] = static_cast<int>(std::strtol(val.c_str(), nullptr, 10));
					cfg.bel[id][1] = komma == std::string::npos ? 0 : static_cast<int>(std::strtol(val.c_str() + komma + 1, nullptr, 10));
				}
			}
			else if (k == "trilinear") cfg.tri = std::clamp(v, 0, 2);
			else if (k == "effekte") { const std::string val = line.substr(eq + 1); cfg.fx = val == "original-plus" ? 1 : val == "klar" ? 2 : val == "filmisch" ? 3 : 0; }
			else if (k == "texturpakete") cfg.packs = line.substr(eq + 1);
			else if (k == "online_server") cfg.onlineServer = line.substr(eq + 1);
			else if (k == "online_name") cfg.onlineName = line.substr(eq + 1);
			else if (k == "online_passwort") cfg.onlinePw = line.substr(eq + 1);
			else if (k == "online_favoriten") cfg.onlineFavs = line.substr(eq + 1);
		}
		if (aspektAlt && !aspektNeu) cfg.aspect = 4; // 1.0.x default 16:9 -> fit the screen (16:10 without bars)
		// 20 Dec 2026 (user test at 32:9: graphics errors and the mouse misbehaves): "fit any screen" is held back for 1.6.0,
		// it comes back fixed later. Saved 4 becomes 16:9. PS2XGS_ASPECT_FIT=1 keeps it (research).
		{ static const bool fitAn = std::getenv("PS2XGS_ASPECT_FIT") != nullptr; if (cfg.aspect == 4 && !fitAn) cfg.aspect = 0; }
		belegungPruefen();
	}
	void belegungPruefen()
	{
		// Call without the lock (load holds it): replace older/missing bindings with the current defaults
		if (cfg.belVersion < kBelegungVersion)
		{
			for (int i = 0; i < kAnzAktionen; ++i) { cfg.bel[i][0] = kAktionen[i].std1; cfg.bel[i][1] = kAktionen[i].std2; }
			cfg.belVersion = kBelegungVersion;
		}
	}
	std::string ccZeilen(const Cfg& c)
	{
		std::string z;
		for (int i = 0; i < kAnzCc; ++i) z += std::string("\n") + kCc[i].key + "=" + (c.cc[i] ? "1" : "0");
		z += std::string("\nmapmaker_big_budget=") + (c.mmGross ? "1" : "0");
		return z;
	}
	// Profiles (Crystal Cut): complete copies of the settings file in <settings dir>/profiles/<name>.ini
	std::string profilDir() { const std::string d = dir() + "/profiles"; ps2x_mkdir(d.c_str(), 0755); return d; }
	std::vector<std::string> profile()
	{
		std::vector<std::string> out; std::error_code ec;
		for (const auto& e : std::filesystem::directory_iterator(profilDir(), ec))
			if (e.path().extension() == ".ini") out.push_back(e.path().stem().string());
		std::sort(out.begin(), out.end());
		return out;
	}
	static std::string profilName(std::string n)
	{
		std::string o; for (char ch : n) if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_' || ch == ' ') o += ch;
		while (!o.empty() && o.back() == ' ') o.pop_back();
		return o.substr(0, 40);
	}
	// Presets: change only the settings they are about, everything else stays as the player set it
	void preset(Cfg& c, int p)
	{
		switch (p)
		{
		case 0: // Crystal Cut: everything restored on
			for (int i = 0; i < kAnzCc; ++i) c.cc[i] = 1;
			c.leichtPlus = 1; c.fruehStimmen = 1;
			break;
		case 1: // Original (PS2): the game as it shipped
			for (int i = 0; i < kAnzCc; ++i) c.cc[i] = 0;
			c.leichtPlus = 0; c.fruehStimmen = 0; c.mmGegner = 0; c.unlockAll = 0;
			c.nachzieh = 1; c.camBlur = 1; c.reizarm = 100; c.lebensbogen = 100; c.muendung = 100; c.explosion = 100; c.weichSchnitt = 0;
			break;
		case 2: // Steam Deck 60 fps: 2x internal (1280x800), cheap filters, no post effects, frame limiter by V-Sync
			c.upscale = 2; c.fxaa = false; c.cas = 1; c.casSharp = 25; c.aniso = 4; c.tv = 0; c.fx = 0; c.dither = 0; c.vsync = true; c.aspect = 0;
			break;
		case 3: // Weak PC: exactly the "Weak PC" button of the Display tab (original resolution, no extra filters)
			c.upscale = 1; c.autoMax = 0; c.aniso = 0; c.filter = 2; c.cas = 0; c.fxaa = false; c.tv = 0; c.shadeboost = false; c.fx = 0; c.dither = 0;
			break;
		case 5: // 1440p performance (11 Dec 2026, measured): own renderer at the PS2 resolution, AMD FSR 1 x3 -> 1920x1344.
			// Same picture size as 3x native for 63 % less GPU load (RX 7900 XT: 24 % instead of 66 % busy); FSR sharpens itself.
			c.scale = 1; c.fsr = 3; c.cas = 0; c.fxaa = false;
			break;
		case 4: // Low stimulus: no red flash, no camera kick, soft cuts, clear picture
			c.reizarm = 0; c.lebensbogen = 0; c.muendung = 25; c.explosion = 30; c.weichSchnitt = 1; c.nachzieh = 0; c.camBlur = 0; c.rumblePct = 40; c.impactKick = 0; c.impactRand = 0; c.impactAnsage = 0;
			break;
		}
	}
	void save()
	{
		Cfg c;
		{ std::lock_guard<std::mutex> lk(m); c = cfg; }
		std::ostringstream f;
		f << "# " << cfgName() << " - settings (changed in the game menu, ESC/F1 or the Guide button)\n"
		  << "aufloesung=" << c.upscale << "\naufloesung_auto_max=" << c.autoMax << "\nbildformat=" << c.aspect << "\nbildformat_v2=1\nfxaa=" << c.fxaa << "\ncas=" << c.cas
		  << "\ncas_staerke=" << c.casSharp << "\ndithering=" << c.dither << "\ntv_shader=" << c.tv << "\nfarbe=" << c.shadeboost << "\nhelligkeit=" << c.sbB
		  << "\nkontrast=" << c.sbC << "\nsaettigung=" << c.sbS << "\ntexturfilter=" << c.filter << "\nanisotrop=" << c.aniso
		  << "\nvollbild=" << c.fullscreen << "\nfps_anzeige=" << c.showFps << "\nvibration=" << c.rumble
		  << "\nvibration_staerke=" << c.rumblePct << "\nvsync=" << c.vsync << "\nbildrate=" << c.hz << "\nlautstaerke=" << c.volume << "\nkamera_unschaerfe=" << c.camBlur << "\nnachzieheffekt=" << c.nachzieh << "\ntreffer_toenung=" << c.reizarm << "\nlebensbogen=" << c.lebensbogen << "\nmuendungsfeuer=" << c.muendung << "\nexplosionen=" << c.explosion << "\nweiche_schnitte=" << c.weichSchnitt << "\nmapmaker_tastenhilfe=" << c.mmHilfe << "\nstartmenue=" << c.startMenu << "\neffekte=" << (c.fx == 1 ? "original-plus" : c.fx == 2 ? "klar" : c.fx == 3 ? "filmisch" : "aus") << "\ntrilinear=" << c.tri << "\nhd_text=" << c.hdText << "\nmaus_zielen=" << c.maus << "\nmaus_empfindlichkeit=" << c.mausSens << "\nmaus_invertiert=" << c.mausInvert << "\nmaus_zielmodus_dauer=" << c.mausZielmodus << "\nsprache=" << c.lang << "\neingabeanzeige=" << c.showInput << "\nmaus_mit_pad=" << (c.mausMitPad ? 1 : 0) << "\nbelegung_version=" << c.belVersion << "\nzoom_empfindlichkeit=" << c.zoomSens << "\nfadenkreuz=" << c.fadenkreuz << "\nfadenkreuz_immer=" << c.fadenkreuzImmer << "\nzielfernrohr=" << c.scope << "\nonline_plus_effekte=" << c.impact << "\nschaden_stoss=" << c.impactKick << "\ntreffermarker=" << c.impactMarker << "\ntreffer_klang=" << c.impactSound << "\nerfolg_klang=" << c.erfolgKlang << "\nrueckstoss=" << c.impactRecoil << "\nansager=" << c.impactAnsage << "\nschaden_rand=" << c.impactRand << "\nblickwinkel_max=" << c.nickMax << "\nmenue_taste=" << c.menuTaste << "\nalles_frei=" << c.unlockAll << "\nleicht_plus=" << c.leichtPlus << "\nfruehere_stimmen=" << c.fruehStimmen << "\nmapmaker_gegner=" << c.mmGegner << "\npad_modern=" << c.padModern << "\npad_tempo=" << c.padSens << "\ntouch_umschauen=" << c.touchLook << "\ngyro=" << c.gyro << "\nauto_ziel=" << c.autoAim << "\nruhiges_fadenkreuz=" << c.ruhigZiel << "\nleben_unendlich=" << c.cheatHealth << "\nruestung_unendlich=" << c.cheatArmor << "\nmunition_unendlich=" << c.cheatAmmo << "\nsichtfeld=" << c.fov << "\nklassische_grafik=" << (c.eigenR ? 0 : 1) << "\nkantenglaettung=" << c.kanten << "\nfenster_hz=" << c.fensterHz << "\nzwischenbilder=" << c.zwischen << "\nfsr=" << c.fsr << "\ngrafik_api=" << (c.api ? "vulkan" : "opengl") << "\neigene_aufloesung=" << c.scale << ccZeilen(c) << "\ntexturpakete=" << c.packs << "\nonline_server=" << c.onlineServer << "\nonline_name=" << c.onlineName << "\nonline_passwort=" << c.onlinePw << "\nonline_favoriten=" << c.onlineFavs << "\n";
		for (int i = 0; i < kAnzAktionen; ++i)
			f << "taste_" << i << "=" << c.bel[i][0] << "," << c.bel[i][1] << "   # " << kAktionen[i].name << "\n";
		// 23 Dec 2026 (code check): two faults here. A key this menu does not know (written by a newer launcher or by the game: "play
		// anonymously", texture quality) was lost at every save, so such lines now stay as they are. And the file was emptied first
		// and filled afterwards: a crash or a full disk in between left the player without any settings. Now a finished file takes its place.
		static std::mutex schreiben; std::lock_guard<std::mutex> ls(schreiben);
		const std::string pfad = iniPath(), neu = pfad + ".new";
		std::string text = f.str(), z;
		if (cfgEnglish())
		{
			std::istringstream in(text); std::getline(in, z); // deutsche Kopfzeile
			text = std::string("# ") + cfgName() + " - settings (changed in the game menu: ESC/F1 or the Guide button)\n";
			while (std::getline(in, z)) text += cfgZeile(z, true) + "\n";
		}
		{
			std::set<std::string> hat; std::istringstream in(text);
			auto name = [](const std::string& zeile) { const std::string i = cfgZeile(zeile, false); const size_t g = i.find('='); return g == std::string::npos || i[0] == '#' ? std::string() : i.substr(0, g); };
			while (std::getline(in, z)) hat.insert(name(z));
			std::ifstream alt(pfad);
			while (std::getline(alt, z)) { while (!z.empty() && (z.back() == '\r' || z.back() == ' ')) z.pop_back(); const std::string n = name(z); if (!n.empty() && hat.insert(n).second) text += z + "\n"; }
		}
		bool gut; { std::ofstream aus(neu, std::ios::trunc | std::ios::binary); aus << text; aus.flush(); gut = aus.good(); }
		std::error_code ec; if (gut) std::filesystem::rename(neu, pfad, ec);
		if (!gut || ec) { std::fprintf(stderr, "[ps2xgs] the settings could not be saved (%s)\n", ec ? ec.message().c_str() : "write error"); std::filesystem::remove(neu, ec); }
	}
	// ---------- Texturquellen (HD-Text + Pakete) -> zusammengesetzter Ersatzordner ----------
	// Sources: <dir>/texturquellen/<name>/... (hd-text = our re-typeset pages; packs are imported by the start script from
	// texturpakete/*.zip|7z|rar importiert). Ziel: <Textures>/<serial>/replacements als Verweise (Symlinks); spaetere
	// source overrides earlier ones, HD text last. PS2XGS_TEXDIR (test runs) turns the management off.
	// PS2XGS_TEXQUELLEN: directory with the texture sources (start script: <project>/build/texturquellen), otherwise ~/.config/...
	// Folder inside the settings directory. With English settings (PS2XGS_CFG_EN=1) the folder has an English name;
	// a folder left by an older version under the old name is renamed once.
	std::string cfgOrdner(const char* alt, const char* neu)
	{
		if (!cfgEnglish()) return dir() + "/" + alt;
		const std::string n = dir() + "/" + neu, a = dir() + "/" + alt;
		std::error_code ec;
		if (!std::filesystem::exists(n, ec) && std::filesystem::exists(a, ec)) { std::filesystem::rename(a, n, ec); if (ec) return a; }
		return n;
	}
	std::string quellenDir()
	{
		if (const char* q = std::getenv("PS2XGS_TEXQUELLEN"); q && *q) return q;
		return cfgOrdner("texturquellen", "texture_sources");
	}
	std::string texRoot()
	{
		if (const char* t = std::getenv("PS2XGS_TEXDIR"); t && *t) return t;
		return cfgOrdner("texturen", "textures");
	}
	bool texManaged() { const char* t = std::getenv("PS2XGS_TEXDIR"); return !(t && *t); }
	std::vector<std::string> listSources()
	{
		std::vector<std::string> out;
		std::error_code ec;
		for (const auto& e : std::filesystem::directory_iterator(quellenDir(), ec))
			if (e.is_directory(ec) && e.path().filename() != "hd-text" && e.path().filename().string()[0] != '.')
				out.push_back(e.path().filename().string());
		std::sort(out.begin(), out.end());
		return out;
	}
	std::vector<std::string> listSources();
	std::vector<std::string> activePacks(const std::string& p)
	{
		if (p == "*") return listSources();
		std::vector<std::string> out; std::string cur;
		for (char ch : p + ",") { if (ch == ',') { if (!cur.empty()) out.push_back(cur); cur.clear(); } else cur += ch; }
		return out;
	}
	void setPackActive(std::string& packs, const std::string& name, bool on)
	{
		auto v = activePacks(packs);
		v.erase(std::remove(v.begin(), v.end(), name), v.end());
		if (on) v.push_back(name);
		std::string j; for (const auto& x : v) { if (!j.empty()) j += ','; j += x; }
		packs = j;
	}
	bool sameCfg(const Cfg& a, const Cfg& b)
	{
		return a.upscale == b.upscale && a.autoMax == b.autoMax && a.aspect == b.aspect && a.cas == b.cas && a.casSharp == b.casSharp && a.tv == b.tv && a.filter == b.filter &&
		       a.aniso == b.aniso && a.dither == b.dither && a.sbB == b.sbB && a.sbC == b.sbC && a.sbS == b.sbS && a.rumblePct == b.rumblePct &&
		       a.hz == b.hz && a.volume == b.volume && a.camBlur == b.camBlur && a.nachzieh == b.nachzieh && a.reizarm == b.reizarm && a.lebensbogen == b.lebensbogen && a.muendung == b.muendung && a.explosion == b.explosion && a.weichSchnitt == b.weichSchnitt && a.mmHilfe == b.mmHilfe && a.fxaa == b.fxaa && a.shadeboost == b.shadeboost &&
		       a.fullscreen == b.fullscreen && a.showFps == b.showFps && a.rumble == b.rumble && a.vsync == b.vsync && a.startMenu == b.startMenu &&
		       a.hdText == b.hdText && a.unlockAll == b.unlockAll && a.leichtPlus == b.leichtPlus && a.mmGross == b.mmGross && a.fruehStimmen == b.fruehStimmen && a.mmGegner == b.mmGegner && std::memcmp(a.cc, b.cc, sizeof(a.cc)) == 0 && a.padModern == b.padModern && a.padSens == b.padSens && a.touchLook == b.touchLook && a.gyro == b.gyro && a.autoAim == b.autoAim && a.ruhigZiel == b.ruhigZiel && a.cheatHealth == b.cheatHealth && a.cheatArmor == b.cheatArmor && a.cheatAmmo == b.cheatAmmo && a.fov == b.fov && a.maus == b.maus && a.mausSens == b.mausSens && a.mausInvert == b.mausInvert && a.mausZielmodus == b.mausZielmodus && a.fadenkreuz == b.fadenkreuz && a.fadenkreuzImmer == b.fadenkreuzImmer && a.scope == b.scope && a.impact == b.impact && a.impactKick == b.impactKick && a.impactMarker == b.impactMarker && a.impactSound == b.impactSound && a.erfolgKlang == b.erfolgKlang && a.impactRecoil == b.impactRecoil && a.impactAnsage == b.impactAnsage && a.impactRand == b.impactRand && a.nickMax == b.nickMax && a.menuTaste == b.menuTaste && a.lang == b.lang && a.showInput == b.showInput && a.mausMitPad == b.mausMitPad &&
		       a.zoomSens == b.zoomSens && std::memcmp(a.bel, b.bel, sizeof(a.bel)) == 0 && a.packs == b.packs && a.fx == b.fx && a.tri == b.tri && a.eigenR == b.eigenR && a.kanten == b.kanten && a.fensterHz == b.fensterHz && a.zwischen == b.zwischen && a.fsr == b.fsr && a.api == b.api && a.scale == b.scale &&
		       a.onlineServer == b.onlineServer && a.onlineName == b.onlineName && a.onlinePw == b.onlinePw && a.onlineFavs == b.onlineFavs;
	}
	// Key as PCSX2 builds it when loading: "<TEX0 hash>-<CLUT hash>-<bits>" without the old TCC bit (0x4000)
	// that older packs still carry in the name (RemoveUnusedBits). Same key = same texture.
	static std::string texKey(const std::string& file)
	{
		const auto dot = file.find('.');
		std::string base = file.substr(0, dot);
		const auto d = base.rfind('-');
		if (d == std::string::npos) return base;
		unsigned long bits = std::strtoul(base.c_str() + d + 1, nullptr, 16) & ~0x4000ul;
		char b[16]; std::snprintf(b, sizeof(b), "%08lx", bits);
		return base.substr(0, d + 1) + b;
	}
	// keys: textures already covered (packs first); a source with nurNeue=true only fills gaps.
	static void linkTree(const std::filesystem::path& src, const std::filesystem::path& dst, unsigned& n,
		std::set<std::string>& keys, bool nurNeue = false)
	{
		std::error_code ec;
		// <source>/.ausschluss.txt: file names that are not replaced (e.g. palette textures whose replacement forces PCSX2
		// onto the slow path: every palette variant converted separately -> draw calls x3..x8)
		std::set<std::string> aus;
		{
			std::ifstream f((src / ".ausschluss.txt").string());
			std::string l;
			while (std::getline(f, l))
				if (!l.empty() && l[0] != '#') { while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back(); aus.insert(l); }
		}
		for (const auto& e : std::filesystem::recursive_directory_iterator(src, std::filesystem::directory_options::follow_directory_symlink, ec))
		{
			if (!e.is_regular_file(ec)) continue;
			std::string ext = e.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
			if (ext != ".png" && ext != ".dds") continue;
			if (aus.count(e.path().filename().string())) continue;
			const std::string key = texKey(e.path().filename().string());
			if (nurNeue && keys.count(key)) continue;
			keys.insert(key);
			const auto to = dst / e.path().filename();
			// The alpha side file (tools/dds_alpha.py) is read through the real path, no link of its own needed
			std::filesystem::remove(to, ec);
			std::filesystem::create_symlink(std::filesystem::absolute(e.path()), to, ec);
			if (ec) { ec.clear(); std::filesystem::create_hard_link(e.path(), to, ec); }
			if (ec) { ec.clear(); std::filesystem::copy_file(e.path(), to, std::filesystem::copy_options::overwrite_existing, ec); }
			if (!ec) ++n;
		}
	}
	// The own renderer reads the same assembled folder (ps2xgs_texrepl_dir): its path and a counter that goes up after
	// every assembly, so the renderer re-reads the folder when packs are switched in the menu.
	std::mutex texDirMx; std::string texDirAkt; std::atomic<int> texDirGen{0};
	unsigned assembleTexturesInner();
	unsigned assembleTextures()
	{
		const unsigned n = assembleTexturesInner();
		const std::string d = (std::filesystem::path(texRoot()) / envOr("PS2XGS_SERIAL", "SLUS-20314") / "replacements").string();
		{ std::lock_guard<std::mutex> lk(texDirMx); texDirAkt = d; }
		texDirGen.fetch_add(1);
		return n;
	}
	unsigned assembleTexturesInner()
	{
		if (!texManaged()) return 0;
		std::error_code ec;
		const std::filesystem::path root = texRoot();
		const auto dst = root / envOr("PS2XGS_SERIAL", "SLUS-20314") / "replacements"; // PCSX2-Ordnername = Seriennummer
		const auto marker = dst / ".verwaltet";
		std::filesystem::create_directories(dst, ec);
		if (!std::filesystem::exists(marker, ec))
		{
			// Save existing files (copied by hand or by earlier start scripts) once as the source "alt"
			const auto alt = std::filesystem::path(quellenDir()) / "alt" / "replacements";
			bool any = false;
			for (const auto& e : std::filesystem::directory_iterator(dst, ec))
				if (e.is_regular_file(ec) && !e.is_symlink(ec)) { if (!any) { std::filesystem::create_directories(alt, ec); any = true; } std::filesystem::rename(e.path(), alt / e.path().filename(), ec); }
			std::ofstream(marker.string()) << "This folder is managed by the game menu (Textures) - it only holds links to the texture sources.\n";
		}
		// Everything in the managed folder is a link (Linux) or a hard link/copy (Windows, where links need extra rights):
		// clear it all except the marker, otherwise textures of a switched-off pack would stay active on Windows.
		{
			std::vector<std::filesystem::path> weg;
			for (const auto& e : std::filesystem::directory_iterator(dst, ec))
				if (e.path().filename() != ".verwaltet" && (e.is_symlink(ec) || e.is_regular_file(ec))) weg.push_back(e.path());
			for (const auto& w : weg) std::filesystem::remove(w, ec);
		}
		unsigned n = 0;
		const auto q = std::filesystem::path(quellenDir());
		std::string pk; bool hd; { std::lock_guard<std::mutex> lk(m); pk = cfg.packs; hd = cfg.hdText; }
		// Packs first: if they bring a text page themselves (e.g. Origami: all languages, original font),
		// the pack wins; our re-typeset pages only fill pages no active pack covers.
		std::set<std::string> keys;
		for (const auto& name : activePacks(pk)) linkTree(q / name, dst, n, keys);
		if (hd)
		{
			// TS2 HD text (5 Dec): the re-rendered font pages ship with the game in <approot>/hd-text (tools/hdtext); a
			// user folder texture_sources/hd-text still takes precedence (SotC keeps its own there).
			std::filesystem::path h = q / "hd-text";
			if (!std::filesystem::exists(h, ec))
				if (const char* ar = std::getenv("PS2XGS_APPROOT"); ar && *ar) h = std::filesystem::path(ar) / "hd-text";
			linkTree(h, dst, n, keys, true);
		}
		return n;
	}
	// transfer into the PCSX2 settings (CPU thread or before the start)
	// Internal resolution "auto" (9): about 1.5x the window height -> supersampling (smooth edges, sharp textures; better
	// than FXAA in the comparison aa720). 1080p -> 4x, 1440p -> 5x, 4K -> 6x (cap: 8x at 4K is too much for mid GPUs).
	std::atomic<int> autoStufe{0};
	std::atomic<int> autoAbzug{0};   // steps the frame rate guard took off the "auto" scale in this session
	int autoAufloesung()
	{
		const u32 h = s_wi.surface_height ? s_wi.surface_height : 1080u;
		// Steam Deck (Valve board): 2x like its default - battery and frame rate before supersampling
		static const bool deck = [] {
#ifdef __linux__
			std::ifstream dv("/sys/devices/virtual/dmi/id/board_vendor"); std::string v; std::getline(dv, v);
			const char* sd = std::getenv("SteamDeck"); return v.rfind("Valve", 0) == 0 || (sd && *sd == '1');
#else
			return false;
#endif
		}();
		int basis = deck ? 2 : std::clamp(static_cast<int>((h * 3u + 2u * 448u - 1u) / (2u * 448u)), 2, 6);
		{ std::lock_guard<std::mutex> lk(m); if (cfg.autoMax > 0) basis = std::min(basis, cfg.autoMax); }   // learned in an earlier session (1.4.3)
		return std::clamp(basis - autoAbzug.load(), 1, 6);
	}
	// Frame rate guard for the "auto" resolution: if the game stays clearly below its normal rate for 10 seconds (GPU too
	// weak for the supersampling), auto goes down one step (not below 2x) and stays there for this session. A fixed
	// resolution chosen by the player is never touched. PS2XGS_AUTOGUARD_TEST=<vps> feeds a rate for test runs.
	void autoWaechter(float vps)
	{
		static const float testVps = [] { const char* e = std::getenv("PS2XGS_AUTOGUARD_TEST"); return e ? static_cast<float>(std::atof(e)) : 0.f; }();
		static const auto t0 = std::chrono::steady_clock::now();
		static double schlechtSeit = -1.0, letzte = -1000.0; static float beste = 0.f;
		const double jetzt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		int u; { std::lock_guard<std::mutex> lk(m); u = cfg.upscale; }
		if (u != 9 || autoStufe.load() <= 1 || open.load() || ps2xhot::turbo.load() || jetzt < 12.0) { schlechtSeit = -1.0; return; }
		if (testVps > 0.f) { vps = testVps; beste = std::max(beste, 60.f); }
		// nominal rate: the game runs at 50 (PAL) or 60 (NTSC) VBlanks per second; short catch-up bursts above that do not count
		// (taken over only after 6 measurements in a row at that rate)
		{
			static int n60 = 0, n50 = 0;
			n60 = std::fabs(vps - 60.f) < 1.5f ? n60 + 1 : 0; n50 = std::fabs(vps - 50.f) < 1.5f ? n50 + 1 : 0;
			if (n60 >= 6) beste = 60.f; else if (n50 >= 6) beste = 50.f;
		}
		// a PC that is too slow from the first frame never shows the nominal rate: assume 60 after 45 s, otherwise the
		// guard would never step down exactly where it is needed (GTX 1050 at 1080p: auto = 4x, about 20 fps)
		if (beste < 45.f && jetzt > 30.0) beste = 60.f;
		if (beste < 45.f || vps <= 1.f || vps >= 0.88f * beste) { schlechtSeit = -1.0; return; }
		if (schlechtSeit < 0.0) { schlechtSeit = jetzt; return; }
		if (jetzt - schlechtSeit < 6.0 || jetzt - letzte < 10.0) return;
		letzte = jetzt; schlechtSeit = -1.0;
		const int neu = autoAbzug.fetch_add(1) + 1;
		Console.WriteLn(fmt::format("[ps2xmenu] frame rate guard: {:.1f} of {:.1f} per second for 10 s - auto resolution one step down ({}x -> {}x)", vps, beste, autoStufe.load(), autoAufloesung()));
		(void)neu;
		{ const int stufe = autoAufloesung(); { std::lock_guard<std::mutex> lk(m); cfg.autoMax = stufe; } autoAbzug.store(0); save(); }   // keep it for the next sessions (1.4.3); the cap now holds the step
		applyPending.store(true);
	}
	// window size changed (fullscreen, resize): with "auto" re-apply the settings when the level changes
	void fensterGroesse()
	{
		int u;
		{ std::lock_guard<std::mutex> lk(m); u = cfg.upscale; }
		if (u == 9 && autoStufe.load() != 0 && autoAufloesung() != autoStufe.load())
			applyPending.store(true);
	}
	void toSettings(SettingsInterface& si)
	{
		Cfg c;
		{ std::lock_guard<std::mutex> lk(m); c = cfg; }
		if (c.upscale == 9)
		{
			const int a = autoAufloesung();
			autoStufe.store(a);
			Console.WriteLn(fmt::format("[ps2xmenu] internal resolution auto: {}x (window height {})", a, s_wi.surface_height));
			c.upscale = a;
		}
		// Aspect: 0 = 16:9 (the game's widescreen mode forced), 1 = as the game option, 2 = 4:3, 3 = fill the window
		const bool wide = (c.aspect == 0) || (c.aspect == 4) || (c.aspect == 1 && gameWide.load());
		// Own renderer: PCSX2 draws nothing, its upscale only sizes the frame our picture is merged into (before the post
		// effects). That frame gets exactly our picture's size (real 2x and/or FSR), so nothing is scaled down there.
		{
			const int own = std::max(1, c.scale) * (c.fsr >= 2 ? c.fsr : 1);
			si.SetFloatValue("EmuCore/GS", "upscale_multiplier", static_cast<float>(c.eigenR ? own : c.upscale));
		}
		si.SetStringValue("EmuCore/GS", "VideoCaptureCodec", envOr("PS2XGS_CAPTURE_CODEC", "libx264"));
		si.SetIntValue("EmuCore/GS", "VideoCaptureBitrate", std::atoi(envOr("PS2XGS_CAPTURE_KBPS", "40000")));
		// x264: constant quality instead of bitrate, fast preset (real time at 4K/60 on many cores); PS2XGS_CAPTURE_PARAMS overrides
		si.SetBoolValue("EmuCore/GS", "EnableVideoCaptureParameters", true);
		si.SetStringValue("EmuCore/GS", "VideoCaptureParameters", envOr("PS2XGS_CAPTURE_PARAMS", "crf=16:preset=veryfast"));
		si.SetStringValue("EmuCore/GS", "CaptureContainer", "mp4");
		si.SetBoolValue("EmuCore/GS", "EnableVideoCapture", true);
		// Record sound too (PS2XGS_CAPTURE_AUDIO=0 for test runs without audio output: otherwise the video waits for audio packets)
		si.SetBoolValue("EmuCore/GS", "EnableAudioCapture", std::atoi(envOr("PS2XGS_CAPTURE_AUDIO", "1")) != 0);
		si.SetIntValue("EmuCore/GS", "AudioCaptureBitrate", 192);
		si.SetStringValue("EmuCore/GS", "AudioCaptureCodec", "aac");
		// 4 = ultrawide: the game renders with the window's aspect ratio (ps2xgs_aspect_milli), the picture fills the window
		si.SetStringValue("EmuCore/GS", "AspectRatio", (c.aspect == 3 || c.aspect == 4) ? "Stretch" : (wide ? "16:9" : "4:3"));
		si.SetBoolValue("EmuCore/GS", "fxaa", c.fxaa);
		si.SetIntValue("EmuCore/GS", "CASMode", c.cas);
		si.SetIntValue("EmuCore/GS", "CASSharpness", c.casSharp);
		// PS2 dithering: upscaled it becomes a fine grid pattern on faces/walls -> off in the remaster preset
		si.SetIntValue("EmuCore/GS", "dithering_ps2", c.dither);
		// Oberste/unterste Bildzeile enthaelt Restdaten (bunte Pixel am Bildrand) -> je 2 Zeilen abschneiden
		si.SetIntValue("EmuCore/GS", "CropTop", 2);
		si.SetIntValue("EmuCore/GS", "CropBottom", 2);
		si.SetIntValue("EmuCore/GS", "TVShader", c.tv);
		si.SetBoolValue("EmuCore/GS", "ShadeBoost", c.shadeboost);
		si.SetIntValue("EmuCore/GS", "ShadeBoost_Brightness", c.sbB);
		si.SetIntValue("EmuCore/GS", "ShadeBoost_Contrast", c.sbC);
		si.SetIntValue("EmuCore/GS", "ShadeBoost_Saturation", c.sbS);
		si.SetIntValue("EmuCore/GS", "filter", c.filter);
		si.SetIntValue("EmuCore/GS", "MaxAnisotropy", c.aniso);
		// Reddit report 2 Dec (ground textures change while turning): "Forced" trilinear is only needed for the mipmaps of
		// replacement textures. Without an active texture pack the game now gets PCSX2's default "Automatic", as the
		// original. TS2_TRI_ROH=1 = always exactly as set.
		{
			int tri = c.tri == 0 ? -1 : c.tri == 1 ? 1 : 2;   // TriFiltering: Automatic/PS2/Forced
			static const bool roh = std::getenv("TS2_TRI_ROH") != nullptr;
			if (tri == 2 && !roh)
			{
				bool packDa = false; std::error_code ec;
				for (const auto& name : activePacks(c.packs))
					if (std::filesystem::is_directory(std::filesystem::path(quellenDir()) / name, ec)) { packDa = true; break; }
				if (!packDa) tri = -1;
			}
			si.SetIntValue("EmuCore/GS", "TriFilter", tri);
		}
		static const bool showcase = std::getenv("PS2XGS_SHOWCASE") != nullptr;   // recordings: no FPS counter in the picture
		// 31 Dec 2026: the FPS display is the bridge's own counter now (ps2xfps), PCSX2's showed the emulated rate
		(void)showcase;
		si.SetBoolValue("EmuCore/GS", "OsdShowFPS", false);
		si.SetIntValue("EmuCore/GS", "OsdPerformancePos", 0);
		si.SetBoolValue("EmuCore/GS", "OsdShowResolution", false);
		si.SetBoolValue("EmuCore/GS", "OsdShowGSStats", false);
		// No PCSX2 on-screen messages in the picture ("Controller 1 has no input bindings", "Failed to open patches zip"):
		// they are about PCSX2's own setup, which the port does not use. The bridge shows its own notices (toasts).
		si.SetIntValue("EmuCore/GS", "OsdMessagesPos", 0); // OsdOverlayPos::None
		si.SetIntValue("EmuCore/GS", "VsyncEnable", c.vsync ? 1 : 0);
		si.SetBoolValue("EmuCore/GS", "hw_mipmap", true);           // Mipmaps in hardware: no shimmering in the distance
		si.SetIntValue("EmuCore/GS", "linear_present_mode", 1);     // weiches Herunterrechnen = Supersampling-Effekt
	}

	// ---------- Zeichnen (GS-Thread) ----------
	u32 s_prevNav = 0;
	void feedInput()
	{
		ImGuiIO& io = ImGui::GetIO();
		io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
		io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
		const u32 n = nav.load();
		const u32 ch = n ^ s_prevNav;
		static const ImGuiKey kKeys[6] = {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft,
			ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight};
		for (int i = 0; i < 6; ++i)
			if (ch & (1u << i))
				io.AddKeyEvent(kKeys[i], (n >> i) & 1u);
		s_prevNav = n;
		const int mx = mouseX.load(), my = mouseY.load();
		if (mx >= 0)
			io.AddMousePosEvent(static_cast<float>(mx), static_cast<float>(my));
		static u32 s_prevMb = 0;
		const u32 mb = mouseBtn.load();
		for (int i = 0; i < 3; ++i)
			if ((mb ^ s_prevMb) & (1u << i))
				io.AddMouseButtonEvent(i, (mb >> i) & 1u);
		s_prevMb = mb;
		if (const int w = wheel.exchange(0))
			io.AddMouseWheelEvent(0.0f, static_cast<float>(w));
	}

	void style()
	{
		// TimeSplitters 2: deep blue-black, cyan lines, green highlight, white text - like the game's menus
		ImGuiStyle& st = ImGui::GetStyle();
		st.WindowRounding = 4.0f; st.FrameRounding = 3.0f; st.GrabRounding = 3.0f; st.TabRounding = 3.0f; st.PopupRounding = 4.0f; st.ScrollbarRounding = 3.0f;
		st.WindowBorderSize = 1.0f; st.FrameBorderSize = 0.0f; st.TabBorderSize = 0.0f;
		st.WindowPadding = ImVec2(26, 20); st.FramePadding = ImVec2(10, 6); st.ItemSpacing = ImVec2(10, 8); st.ItemInnerSpacing = ImVec2(8, 6); st.CellPadding = ImVec2(8, 5);
		ImVec4* c = st.Colors;
		const ImVec4 cyan(0.42f, 0.86f, 1.00f, 1.0f), green(0.50f, 1.00f, 0.42f, 1.0f);
		c[ImGuiCol_WindowBg] = ImVec4(0.025f, 0.045f, 0.10f, 0.95f);
		c[ImGuiCol_PopupBg] = ImVec4(0.03f, 0.05f, 0.11f, 0.98f);
		c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
		c[ImGuiCol_Border] = ImVec4(cyan.x, cyan.y, cyan.z, 0.45f);
		c[ImGuiCol_Text] = ImVec4(0.94f, 0.97f, 1.00f, 1.0f);
		c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.66f, 0.80f, 1.0f);
		c[ImGuiCol_FrameBg] = ImVec4(0.08f, 0.14f, 0.27f, 0.92f);
		c[ImGuiCol_FrameBgHovered] = ImVec4(0.13f, 0.24f, 0.43f, 0.95f);
		c[ImGuiCol_FrameBgActive] = ImVec4(0.17f, 0.32f, 0.56f, 1.0f);
		c[ImGuiCol_Button] = ImVec4(0.10f, 0.20f, 0.37f, 0.95f);
		c[ImGuiCol_ButtonHovered] = ImVec4(0.17f, 0.42f, 0.68f, 1.0f);
		c[ImGuiCol_ButtonActive] = ImVec4(0.24f, 0.62f, 0.92f, 1.0f);
		c[ImGuiCol_Header] = ImVec4(0.13f, 0.28f, 0.50f, 0.90f);
		c[ImGuiCol_HeaderHovered] = ImVec4(0.19f, 0.44f, 0.72f, 0.95f);
		c[ImGuiCol_HeaderActive] = ImVec4(0.25f, 0.60f, 0.92f, 1.0f);
		c[ImGuiCol_Tab] = ImVec4(0.06f, 0.11f, 0.22f, 1.0f);
		c[ImGuiCol_TabHovered] = ImVec4(0.19f, 0.44f, 0.72f, 1.0f);
		c[ImGuiCol_TabSelected] = ImVec4(0.15f, 0.36f, 0.64f, 1.0f);
		c[ImGuiCol_TabSelectedOverline] = cyan;
		c[ImGuiCol_TabDimmed] = c[ImGuiCol_Tab];
		c[ImGuiCol_TabDimmedSelected] = c[ImGuiCol_TabSelected];
		c[ImGuiCol_SliderGrab] = cyan;
		c[ImGuiCol_SliderGrabActive] = ImVec4(0.65f, 1.0f, 1.0f, 1.0f);
		c[ImGuiCol_CheckMark] = green;
		c[ImGuiCol_NavCursor] = green;
		c[ImGuiCol_Separator] = ImVec4(cyan.x, cyan.y, cyan.z, 0.35f);
		c[ImGuiCol_TableHeaderBg] = ImVec4(0.09f, 0.17f, 0.32f, 1.0f);
		c[ImGuiCol_TableBorderLight] = ImVec4(cyan.x, cyan.y, cyan.z, 0.15f);
		c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.03f);
		c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0.2f);
		c[ImGuiCol_ScrollbarGrab] = ImVec4(0.17f, 0.42f, 0.68f, 0.8f);
	}

	std::string memcardInfo()
	{
		const char* mc = std::getenv("SOTC_MEMCARD");
		if (!mc || !*mc)
			return tr("Memory card: not set");
		struct stat sb{};
		if (stat(mc, &sb) != 0)
			return std::string(tr("Memory card: ")) + mc + tr(" (still empty)");
		char tbuf[64];
		std::strftime(tbuf, sizeof(tbuf), "%d.%m.%Y %H:%M", std::localtime(&sb.st_mtime));
		return std::string(tr("Memory card: ")) + mc + tr("\nLast saved: ") + tbuf;
	}

	// ---- 11 Dec 2026 menu overhaul (user: drop-downs and tick boxes looked cheap): one row per setting, the name on
	// the left, the control on the right; switches instead of tick boxes, a row of choice buttons instead of a
	// drop-down whenever the choices fit, a plain bar for numbers. Same look as the launcher.
	namespace mw
	{
		inline ImVec4 gelb() { return ImVec4(0.949f, 0.706f, 0.227f, 1.0f); }
		inline ImVec4 feld() { return ImVec4(0.102f, 0.133f, 0.192f, 1.0f); }
		inline ImVec4 feldH() { return ImVec4(0.149f, 0.196f, 0.278f, 1.0f); }
		inline ImU32 linie() { return IM_COL32(31, 42, 59, 255); }
		inline std::string sichtbar(const char* l) { std::string s(l); const size_t k = s.find("##"); return k == std::string::npos ? s : s.substr(0, k); }
		// starts a row: the name on the left, returns the screen position of the row; the control goes right
		struct Zeile
		{
			ImVec2 p; float w, h;
			Zeile(const char* label, float hoehe = 0.0f)
			{
				p = ImGui::GetCursorScreenPos(); w = ImGui::GetContentRegionAvail().x; h = hoehe > 0.0f ? hoehe : ImGui::GetFrameHeight() * 1.45f;
				const std::string t = sichtbar(label);
				const float th = ImGui::GetTextLineHeight();
				ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, p.y + (h - th) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), t.c_str());
			}
			void rechts(float breite) { ImGui::SetCursorScreenPos(ImVec2(p.x + w - breite, p.y + (h - ImGui::GetFrameHeight()) * 0.5f)); }
			void ende()
			{
				ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h), linie());
				ImGui::SetCursorScreenPos(p); ImGui::Dummy(ImVec2(w, h + 1.0f));
			}
		};
	}
	// switch row (replaces the tick box); the whole row is one button, so the pad and the mouse both work on it
	bool schalter(const char* label, bool* v)
	{
		ImGui::PushID(label);
		mw::Zeile z(label);
		ImGui::SetCursorScreenPos(z.p);
		const bool klick = ImGui::InvisibleButton("##zeile", ImVec2(z.w, z.h));
		const bool hov = ImGui::IsItemHovered() || ImGui::IsItemFocused();
		if (klick) *v = !*v;
		ImDrawList* dl = ImGui::GetWindowDrawList();
		if (hov) dl->AddRectFilled(ImVec2(z.p.x - 6.0f, z.p.y), ImVec2(z.p.x + z.w, z.p.y + z.h), IM_COL32(255, 255, 255, 10), 4.0f);
		const float sh = ImGui::GetFrameHeight() * 0.8f, sw = sh * 1.9f;
		const ImVec2 a(z.p.x + z.w - sw, z.p.y + (z.h - sh) * 0.5f);
		dl->AddRectFilled(a, ImVec2(a.x + sw, a.y + sh), ImGui::GetColorU32(*v ? mw::gelb() : mw::feldH()), sh * 0.5f);
		const float r = sh * 0.5f - 3.0f;
		dl->AddCircleFilled(ImVec2(*v ? a.x + sw - sh * 0.5f : a.x + sh * 0.5f, a.y + sh * 0.5f), r, *v ? IM_COL32(11, 15, 23, 255) : IM_COL32(143, 155, 176, 255));
		const std::string t = mw::sichtbar(label);
		// the row draws its name itself; redraw it on top of the hover tint
		dl->AddText(ImVec2(z.p.x, z.p.y + (z.h - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), t.c_str());
		ImGui::SetCursorScreenPos(z.p); ImGui::Dummy(ImVec2(z.w, z.h + 1.0f));
		dl->AddLine(ImVec2(z.p.x, z.p.y + z.h), ImVec2(z.p.x + z.w, z.p.y + z.h), mw::linie());
		ImGui::PopID();
		// tooltips (hilfe) look at the last item: keep it the row
		return klick;
	}
	// choice row: buttons when they fit in about 60 % of the row, otherwise a drop-down on the right
	bool combo(const char* label, int* v, const char* const* items, int n)
	{
		ImGui::PushID(label);
		mw::Zeile z(label);
		const ImGuiStyle& st = ImGui::GetStyle();
		float summe = 0.0f; for (int i = 0; i < n; ++i) summe += ImGui::CalcTextSize(items[i]).x + st.FramePadding.x * 2.0f + 4.0f;
		bool geaendert = false;
		if (summe <= z.w * 0.6f)
		{
			z.rechts(summe);
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
			for (int i = 0; i < n; ++i)
			{
				if (i) ImGui::SameLine();
				const bool an = *v == i;
				ImGui::PushStyleColor(ImGuiCol_Button, an ? mw::gelb() : mw::feld());
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, an ? ImVec4(1.0f, 0.82f, 0.48f, 1.0f) : mw::feldH());
				ImGui::PushStyleColor(ImGuiCol_Text, an ? ImVec4(0.043f, 0.059f, 0.090f, 1.0f) : ImVec4(0.67f, 0.71f, 0.77f, 1.0f));
				ImGui::PushID(i);
				if (ImGui::Button(items[i]) && !an) { *v = i; geaendert = true; }
				ImGui::PopID();
				ImGui::PopStyleColor(3);
			}
			ImGui::PopStyleVar();
		}
		else
		{
			const float bw = std::min(z.w * 0.5f, ImGui::GetFontSize() * 22.0f);
			z.rechts(bw); ImGui::SetNextItemWidth(bw);
			geaendert = ImGui::Combo("##wahl", v, items, n);
		}
		z.ende();
		ImGui::PopID();
		return geaendert;
	}
	bool reglerF(const char* label, float* v, float lo, float hi, const char* fmt)
	{
		ImGui::PushID(label);
		mw::Zeile z(label);
		const float bw = std::min(z.w * 0.45f, ImGui::GetFontSize() * 20.0f);
		z.rechts(bw); ImGui::SetNextItemWidth(bw);
		const bool r = ImGui::SliderFloat("##wert", v, lo, hi, fmt);
		z.ende();
		ImGui::PopID();
		return r;
	}
	// number row: the bar on the right
	bool regler(const char* label, int* v, int lo, int hi, const char* fmt = "%d")
	{
		ImGui::PushID(label);
		mw::Zeile z(label);
		const float bw = std::min(z.w * 0.45f, ImGui::GetFontSize() * 20.0f);
		z.rechts(bw); ImGui::SetNextItemWidth(bw);
		const bool r = ImGui::SliderInt("##wert", v, lo, hi, fmt);
		z.ende();
		ImGui::PopID();
		return r;
	}

// ---------- Online+ hub: ONLINE CO-OP lobby page ----------
// The game side (runtime, ts2lobby) does the networking through the online server; this page only shows its state
// (ps2xgs_text id 5) and queues the player's commands (ps2xgs_text_get id 5).
namespace koop
{
	struct Lobby { std::string session, host; int spieler = 1, ping = -1, level = 0; };
	struct Mitglied { std::string name; bool bereit = false, host = false; int ping = -1, level = 0; std::string figur; };
	struct Zeile { std::string name, text; };
	std::mutex m;
	int zustand = 0, countdown = 0;
	bool ichHost = false;
	std::string status;
	std::vector<Lobby> lobbys;
	std::vector<Mitglied> mitglieder;
	std::vector<Zeile> chat;
	std::deque<std::string> befehle;
	bool sichtbarAlt = false;
	extern std::atomic<bool> bildschirm; extern int modusNr, maxSp; extern std::string modusName, karteName;
	std::string meineFigur = "Sgt Cortez";
	bool voteAn = true; int voteSek = 0, voteMeine = -1, voteN[3] = {}; std::string voteText[3];
	long long zuletztMs = 0;

	void befehl(const std::string& b) { std::lock_guard<std::mutex> lk(m); if (befehle.size() < 16) befehle.push_back(b); }
	static std::vector<std::string> teile(const std::string& z) { std::vector<std::string> v; size_t a = 0; for (;;) { const size_t e = z.find('\t', a); v.push_back(z.substr(a, e == std::string::npos ? e : e - a)); if (e == std::string::npos) break; a = e + 1; } return v; }
	void stand(const char* text)
	{
		std::lock_guard<std::mutex> lk(m);
		lobbys.clear(); mitglieder.clear(); chat.clear(); countdown = 0;
		const std::string t(text); size_t a = 0;
		while (a < t.size())
		{
			size_t e = t.find('\n', a); if (e == std::string::npos) e = t.size();
			const auto f = teile(t.substr(a, e - a)); a = e + 1;
			if (f.empty() || f[0].empty()) continue;
			if (f[0] == "S" && f.size() >= 5) { zustand = std::atoi(f[1].c_str()); ichHost = f[3] == "1"; status = f[4]; }
			else if (f[0] == "L" && f.size() >= 6) lobbys.push_back({f[1], f[2], std::atoi(f[3].c_str()), std::atoi(f[4].c_str()), std::atoi(f[5].c_str())});
			else if (f[0] == "M" && f.size() >= 6) mitglieder.push_back({f[1], f[2] == "1", f[4] == "1", std::atoi(f[3].c_str()), std::atoi(f[5].c_str()), f.size() >= 7 ? f[6] : std::string()});
			else if (f[0] == "F" && f.size() >= 2) meineFigur = f[1];
			else if (f[0] == "X" && f.size() >= 2) voteAn = f[1] == "1";
			else if (f[0] == "W" && f.size() >= 9) { voteSek = std::atoi(f[1].c_str()); voteMeine = std::atoi(f[2].c_str()); for (int i = 0; i < 3; ++i) { voteText[i] = f[3 + 2 * i]; voteN[i] = std::atoi(f[4 + 2 * i].c_str()); } }
			else if (f[0] == "C" && f.size() >= 3) chat.push_back({f[1], f[2]});
			else if (f[0] == "G" && f.size() >= 2) countdown = std::atoi(f[1].c_str());
			else if (f[0] == "V" && f.size() >= 2) { const bool v = f[1] == "1"; if (v != sichtbarAlt) { sichtbarAlt = v; bildschirm.store(v); } }
			else if (f[0] == "O" && f.size() >= 5) { modusNr = std::atoi(f[1].c_str()); maxSp = std::atoi(f[2].c_str()); modusName = f[3]; karteName = f[4]; }
		}
		zuletztMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	std::string naechsterBefehl() { std::lock_guard<std::mutex> lk(m); if (befehle.empty()) return {}; std::string b = befehle.front(); befehle.pop_front(); return b; }

	// ping as 4 signal bars (green / yellow / red)
	static void pingBalken(ImDrawList* dl, ImVec2 p, float h, int ping)
	{
		const int n = ping < 0 ? 0 : ping < 60 ? 4 : ping < 120 ? 3 : ping < 200 ? 2 : 1;
		const ImU32 an = ping < 0 ? IM_COL32(90, 90, 110, 255) : ping < 120 ? IM_COL32(90, 230, 110, 255) : ping < 200 ? IM_COL32(240, 200, 60, 255) : IM_COL32(240, 80, 60, 255);
		const float w = h * 0.22f;
		for (int i = 0; i < 4; ++i)
		{
			const float bh = h * (0.35f + 0.65f * (i + 1) / 4.0f);
			dl->AddRectFilled(ImVec2(p.x + i * w * 1.5f, p.y + h - bh), ImVec2(p.x + i * w * 1.5f + w, p.y + h), i < n ? an : IM_COL32(60, 64, 84, 255), 1.5f);
		}
	}

	// one player card: TS2 frontend look (dark blue glass, glowing cyan frame, gold accents)
	static void karte(const Mitglied* mg, int nr, float w, float h)
	{
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + w, p.y + h);
		const float fs = ImGui::GetFontSize(), t = static_cast<float>(ImGui::GetTime());
		const bool bereit = mg && mg->bereit;
		const ImU32 rahmen = !mg ? IM_COL32(70, 80, 120, 200) : bereit ? IM_COL32(110, 255, 140, 255) : IM_COL32(100, 200, 255, 255);
		dl->AddRectFilledMultiColor(p, q, IM_COL32(14, 22, 52, 235), IM_COL32(22, 34, 78, 235), IM_COL32(10, 14, 34, 235), IM_COL32(8, 10, 26, 235));
		// glow
		for (int i = 1; i <= 3; ++i) dl->AddRect(ImVec2(p.x - i, p.y - i), ImVec2(q.x + i, q.y + i), (rahmen & 0x00FFFFFF) | (static_cast<ImU32>(60 / i) << 24), 10.f + i, 1.5f);
		dl->AddRect(p, q, rahmen, 10.f, 2.0f);
		// header band
		dl->AddRectFilled(p, ImVec2(q.x, p.y + fs * 2.0f), IM_COL32(30, 60, 130, 200), 10.f, ImDrawFlags_RoundCornersTop);
		const char* rolle = nr == 0 ? "PLAYER 1  -  CORTEZ" : "PLAYER 2  -  HART";
		ImGui::PushFont(ps2xschrift::kopf(), fs * 0.8f);
		dl->AddText(ImVec2(p.x + fs * 0.7f, p.y + fs * 0.45f), IM_COL32(255, 205, 80, 255), rolle);
		ImGui::PopFont();
		if (!mg)
		{
			const float a = 0.70f + 0.30f * std::sin(t * 3.0f);
			ImGui::PushFont(ps2xschrift::kopf(), fs * 0.95f);
			const char* w8 = tr("WAITING FOR PLAYER");
			const ImVec2 ts = ImGui::CalcTextSize(w8);
			dl->AddText(ImVec2(p.x + (w - ts.x) * 0.5f, p.y + h * 0.5f - ts.y * 0.2f), IM_COL32(170, 215, 255, static_cast<int>(255 * a)), w8);
			ImGui::PopFont();
		}
		else
		{
			ImGui::PushFont(ps2xschrift::kopf(), fs * 1.35f);
			dl->AddText(ImVec2(p.x + fs * 0.8f, p.y + fs * 2.6f), IM_COL32(235, 245, 255, 255), mg->name.c_str());
			ImGui::PopFont();
			const std::string rang = fmt::format("{} {}  {}", tr("Level"), mg->level, ps2xRang(mg->level));
			dl->AddText(ImVec2(p.x + fs * 0.8f, p.y + fs * 4.4f), ps2xRangFarbe(mg->level), rang.c_str());
			// right column: HOST badge, ping bars + value, right aligned inside the card
			const std::string ps = mg->ping < 0 ? std::string("--") : fmt::format("{} ms", mg->ping);
			const float pw = ImGui::CalcTextSize(ps.c_str()).x, rechts = q.x - fs * 0.8f;
			if (mg->host) { const float hw = ImGui::CalcTextSize("HOST").x; dl->AddText(ImVec2(rechts - hw, p.y + fs * 2.7f), IM_COL32(255, 205, 80, 255), "HOST"); }
			dl->AddText(ImVec2(rechts - pw, p.y + fs * 4.3f), IM_COL32(170, 180, 210, 255), ps.c_str());
			pingBalken(dl, ImVec2(rechts - pw - fs * 1.6f, p.y + fs * 4.3f), fs * 0.9f, mg->ping);
			// ready badge
			const char* b = bereit ? "READY" : "NOT READY";
			ImGui::PushFont(ps2xschrift::kopf(), fs * 0.9f);
			const ImVec2 bs = ImGui::CalcTextSize(b);
			const ImVec2 b0(p.x + fs * 0.8f, q.y - bs.y - fs * 1.1f), b1(b0.x + bs.x + fs * 1.2f, q.y - fs * 0.5f);
			const float puls = bereit ? 0.75f + 0.25f * std::sin(t * 4.0f) : 1.0f;
			dl->AddRectFilled(b0, b1, bereit ? IM_COL32(40, static_cast<int>(170 * puls), 70, 255) : IM_COL32(70, 40, 40, 255), 6.f);
			dl->AddText(ImVec2(b0.x + fs * 0.6f, b0.y + fs * 0.3f), bereit ? IM_COL32(220, 255, 225, 255) : IM_COL32(255, 170, 160, 255), b);
			ImGui::PopFont();
		}
		ImGui::Dummy(ImVec2(w, h));
	}

	// big TS2 style button (orange = main action)
	static bool knopf(const char* t, float w, bool orange, bool an = true)
	{
		ImGui::BeginDisabled(!an);
		// 11 Dec 2026 menu overhaul: main action in the TS2 yellow with dark text, others in the calm field colour
		ImGui::PushStyleColor(ImGuiCol_Button, orange ? ImVec4(0.949f, 0.706f, 0.227f, 1.0f) : ImVec4(0.102f, 0.133f, 0.192f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, orange ? ImVec4(1.0f, 0.82f, 0.48f, 1.0f) : ImVec4(0.149f, 0.196f, 0.278f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_Text, orange ? ImVec4(0.043f, 0.059f, 0.090f, 1.0f) : ImVec4(0.91f, 0.925f, 0.953f, 1.0f));
		ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 1.35f);
		w = std::max(w, ImGui::CalcTextSize(t).x + ImGui::GetFontSize() * 2.0f);   // never clip the label
		const bool r = ImGui::Button(t, ImVec2(w, ImGui::GetFontSize() * 1.8f));
		ImGui::PopFont(); ImGui::PopStyleColor(3); ImGui::EndDisabled();
		return r;
	}

	void seite()
	{
		const ImVec4 gold(1.00f, 0.80f, 0.32f, 1.0f), cyan(0.42f, 0.86f, 1.00f, 1.0f);
		int z, cd; bool host; std::string st; std::vector<Lobby> lb; std::vector<Mitglied> mg; std::vector<Zeile> ch;
		{ std::lock_guard<std::mutex> lk(m); z = zustand; cd = countdown; host = ichHost; st = status; lb = lobbys; mg = mitglieder; ch = chat; }
		const float fs = ImGui::GetFontSize(), breite = ImGui::GetContentRegionAvail().x;
		ImGui::PushFont(ps2xschrift::fett(), fs * 1.5f);
		ImGui::TextColored(gold, "%s", tr("STORY CO-OP ONLINE"));
		ImGui::PopFont();
		ImGui::TextDisabled("%s", tr("Play the whole story together over the internet. Player 1 is Cortez, player 2 is Hart."));
		if (!st.empty()) ImGui::TextColored(gold, "%s", tr(st.c_str()));
		ImGui::Spacing();
		if (z == 0 || z == 1)
		{
			if (knopf(z == 1 ? tr("CONNECTING...") : tr("GO ONLINE"), fs * 14, true, z == 0)) befehl("connect");
			ImGui::TextDisabled("%s", tr("Uses the server you picked under PLAY ONLINE. No port forwarding needed."));
		}
		else if (z == 2)
		{
			if (knopf(tr("CREATE LOBBY"), fs * 14, true)) befehl("create");
			ImGui::Spacing();
			ImGui::SeparatorText(tr("Open lobbies"));
			if (lb.empty()) ImGui::TextDisabled("%s", tr("No open lobby on this server yet. Create one and invite a friend."));
			for (const auto& l : lb)
			{
				ImGui::PushID(l.session.c_str());
				ImDrawList* dl = ImGui::GetWindowDrawList();
				const ImVec2 p = ImGui::GetCursorScreenPos(); const float h = fs * 2.8f;
				dl->AddRectFilled(p, ImVec2(p.x + breite, p.y + h), IM_COL32(16, 26, 60, 220), 8.f);
				dl->AddRect(p, ImVec2(p.x + breite, p.y + h), IM_COL32(90, 170, 255, 180), 8.f, 1.5f);
				ImGui::PushFont(ps2xschrift::kopf(), fs * 1.0f);
				dl->AddText(ImVec2(p.x + fs * 0.8f, p.y + fs * 0.35f), IM_COL32(235, 245, 255, 255), l.host.c_str());
				ImGui::PopFont();
				const std::string rang = fmt::format("{} {}  {}   {}/2", tr("Level"), l.level, ps2xRang(l.level), l.spieler);
				dl->AddText(ImVec2(p.x + fs * 0.8f, p.y + fs * 1.6f), ps2xRangFarbe(l.level), rang.c_str());
				pingBalken(dl, ImVec2(p.x + breite - fs * 12.5f, p.y + fs * 0.9f), fs * 0.9f, l.ping);
				ImGui::SetCursorScreenPos(ImVec2(p.x + breite - fs * 8.5f, p.y + fs * 0.4f));
				if (knopf(tr("JOIN"), fs * 7.8f, true, l.spieler < 2)) befehl("join " + l.session);
				ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + fs * 0.4f));
				ImGui::PopID();
			}
		}
		else if (z >= 3)
		{
			const float kw = (breite - fs) * 0.5f, kh = fs * 9.0f;
			const Mitglied* p1 = nullptr; const Mitglied* p2 = nullptr;
			for (const auto& x : mg) { if (x.host) p1 = &x; else if (!p2) p2 = &x; }
			karte(p1, 0, kw, kh); ImGui::SameLine(0, fs); karte(p2, 1, kw, kh);
			ImGui::Spacing();
			if (z == 4)
			{
				ImGui::PushFont(ps2xschrift::kopf(), fs * 2.2f);
				const std::string s = fmt::format("{} {}", tr("STARTING IN"), std::max(cd, 0));
				const float tw = ImGui::CalcTextSize(s.c_str()).x;
				ImGui::SetCursorPosX((breite - tw) * 0.5f + ImGui::GetStyle().WindowPadding.x);
				ImGui::TextColored(gold, "%s", s.c_str());
				ImGui::PopFont();
				ImGui::TextDisabled("%s", tr("The game restarts in co-op mode on both PCs. Don't touch anything."));
			}
			else
			{
				bool alleBereit = mg.size() >= 2; for (const auto& x : mg) alleBereit = alleBereit && x.bereit;
				if (host) { if (knopf(tr("START CO-OP"), fs * 12, true, alleBereit)) befehl("start"); }
				else
				{
					bool ich = false; for (const auto& x : mg) if (!x.host) ich = x.bereit;
					if (knopf(ich ? tr("NOT READY") : tr("READY"), fs * 12, !ich)) befehl(ich ? "ready 0" : "ready 1");
				}
				ImGui::SameLine();
				if (knopf(tr("LEAVE"), fs * 8, false)) befehl("leave");
				// chat
				ImGui::SeparatorText(tr("Chat"));
				ImGui::BeginChild("##koopchat", ImVec2(0, fs * 6.5f), ImGuiChildFlags_Borders);
				for (const auto& c : ch)
				{
					if (c.name == "*")
					{
						// system lines from the game side ("Lobby created", "<name> joined the lobby", ...) in the menu language
						static const char* kSuffix[] = {" joined the lobby", " left", " lost connection"};
						std::string zeile = tr(c.text.c_str());
						for (const char* sx : kSuffix) { const size_t n = std::strlen(sx); if (c.text.size() > n && c.text.compare(c.text.size() - n, n, sx) == 0) zeile = c.text.substr(0, c.text.size() - n) + tr(sx); }
						ImGui::TextColored(ImVec4(0.55f, 0.75f, 0.95f, 0.85f), "%s", zeile.c_str());
					}
					else { ImGui::TextColored(cyan, "%s:", c.name.c_str()); ImGui::SameLine(); ImGui::TextWrapped("%s", c.text.c_str()); }
				}
				if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f) ImGui::SetScrollHereY(1.0f);
				ImGui::EndChild();
				static char eingabe[120] = {};
				ImGui::SetNextItemWidth(breite - fs * 6.5f);
				const bool enter = ImGui::InputText("##koopmsg", eingabe, sizeof eingabe, ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::SameLine();
				if ((ImGui::Button(tr("Send"), ImVec2(fs * 5.5f, 0)) || enter) && eingabe[0]) { befehl(std::string("chat ") + eingabe); eingabe[0] = 0; ImGui::SetKeyboardFocusHere(-1); }
				if (host && !alleBereit) ImGui::TextDisabled("%s", tr("Start unlocks when player 2 is ready."));
			}
		}
	}
}

namespace koop {
	// ===================== full-screen online lobby (Halo 3 / Reach style, TS2 look) =====================
	// Drawn by the bridge over the game's menu background when the player opens "Co-op Lobby" in the Online+ menu.
	// Left: lobby title, party leader, status, playlist card (mode + map), actions. Right: roster with emblems, team
	// colours, rank, ping, ready/host marks, open slots. Gamepad: d-pad/stick + X select, triangle/circle back.
	// Everything scales with the window: a 16:9 safe area centred in any aspect ratio (4:3 ... 32:9).
	std::atomic<bool> bildschirm{false};
	int modusNr = 0, maxSp = 2; std::string modusName = "Story Co-op", karteName;

	static ImU32 farbeAus(const std::string& s, int helligkeit)
	{
		unsigned h = 2166136261u; for (unsigned char ch : s) h = (h ^ ch) * 16777619u;
		static const ImU32 kF[] = {IM_COL32(230, 90, 60, 255), IM_COL32(70, 170, 255, 255), IM_COL32(250, 200, 60, 255), IM_COL32(120, 220, 110, 255),
			IM_COL32(200, 110, 240, 255), IM_COL32(60, 220, 210, 255), IM_COL32(250, 140, 40, 255), IM_COL32(240, 240, 240, 255)};
		ImU32 c = kF[h % 8];
		if (helligkeit < 100) { ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); v.x *= helligkeit / 100.f; v.y *= helligkeit / 100.f; v.z *= helligkeit / 100.f; c = ImGui::ColorConvertFloat4ToU32(v); }
		return c;
	}
	// player emblem: background disc in one colour, a symbol (star, skull-ish, chevron, ring) in another, from the name
	static void emblem(ImDrawList* dl, ImVec2 c, float r, const std::string& name)
	{
		unsigned h = 5381u; for (unsigned char ch : name) h = h * 33u + ch;
		dl->AddCircleFilled(c, r, farbeAus(name, 45), 24);
		dl->AddCircle(c, r, IM_COL32(255, 255, 255, 120), 24, 1.2f);
		const ImU32 v = farbeAus(name + "#", 100);
		switch (h % 4)
		{
		case 0: { ImVec2 p[10]; for (int i = 0; i < 10; ++i) { const float a = -1.5708f + i * 0.6283f, rr = (i & 1) ? r * 0.32f : r * 0.72f; p[i] = ImVec2(c.x + std::cos(a) * rr, c.y + std::sin(a) * rr); } dl->AddConvexPolyFilled(p, 10, v); break; }
		case 1: dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.1f), r * 0.45f, v, 16); dl->AddRectFilled(ImVec2(c.x - r * 0.28f, c.y + r * 0.2f), ImVec2(c.x + r * 0.28f, c.y + r * 0.55f), v);
			dl->AddCircleFilled(ImVec2(c.x - r * 0.17f, c.y - r * 0.12f), r * 0.12f, farbeAus(name, 45)); dl->AddCircleFilled(ImVec2(c.x + r * 0.17f, c.y - r * 0.12f), r * 0.12f, farbeAus(name, 45)); break;
		case 2: for (int i = 0; i < 2; ++i) { const float y = c.y - r * 0.25f + i * r * 0.38f; dl->AddTriangleFilled(ImVec2(c.x - r * 0.6f, y), ImVec2(c.x, y + r * 0.35f), ImVec2(c.x + r * 0.6f, y), v); } break;
		default: dl->AddCircle(c, r * 0.5f, v, 20, r * 0.22f); break;
		}
	}
	// rank mark: one to three chevrons, colour by rank tier (5 levels per rank)
	static void rangZeichen(ImDrawList* dl, ImVec2 p, float s, int level)
	{
		const ImU32 c = ps2xRangFarbe(level);
		const int n = 1 + std::min(2, (level % 15) / 5);
		for (int i = 0; i < n; ++i) { const float y = p.y + s * 0.15f + i * s * 0.27f; dl->AddTriangleFilled(ImVec2(p.x, y), ImVec2(p.x + s * 0.5f, y + s * 0.25f), ImVec2(p.x + s, y), c); }
		if (level >= 50) dl->AddCircleFilled(ImVec2(p.x + s * 0.5f, p.y + s * 0.95f), s * 0.12f, IM_COL32(255, 220, 90, 255));
	}
	static void tasteSymbol(ImDrawList* dl, ImVec2 c, float r, int art)   // 0 = X (cross), 1 = triangle
	{
		dl->AddCircleFilled(c, r, IM_COL32(20, 24, 36, 230)); dl->AddCircle(c, r, IM_COL32(190, 200, 230, 200), 16, 1.2f);
		if (art == 0) { const float k = r * 0.45f; dl->AddLine(ImVec2(c.x - k, c.y - k), ImVec2(c.x + k, c.y + k), IM_COL32(130, 170, 255, 255), 2.f); dl->AddLine(ImVec2(c.x - k, c.y + k), ImVec2(c.x + k, c.y - k), IM_COL32(130, 170, 255, 255), 2.f); }
		else dl->AddTriangle(ImVec2(c.x, c.y - r * 0.5f), ImVec2(c.x - r * 0.5f, c.y + r * 0.4f), ImVec2(c.x + r * 0.5f, c.y + r * 0.4f), IM_COL32(110, 230, 160, 255), 2.f);
	}
	static bool teamModus(int nr) { return nr == 3 || nr == 4; }   // Team Deathmatch, Capture the Bag

	// one action row in the left panel (Halo style: plain text, highlighted bar when selected). The selection is our
	// own (d-pad/stick or arrows move it, X/Enter or a click activates), so it works without ImGui's nav focus.
	static int s_wahl = 0, s_zeilenN = 0, s_zeileNr = 0; static bool s_aktiv = false;
	static bool aktionZeile(const char* id, const std::string& text, float w, float h, bool an = true)
	{
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const ImVec2 p = ImGui::GetCursorScreenPos();
		const int nr = s_zeileNr++;
		ImGui::BeginDisabled(!an);
		const bool klick = ImGui::InvisibleButton(id, ImVec2(w, h));
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered() && an) s_wahl = nr;
		const bool f = s_wahl == nr;
		const bool r = klick || (f && s_aktiv);
		ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
		if (f && an)
		{
			const float t = static_cast<float>(ImGui::GetTime());
			dl->AddRectFilledMultiColor(p, ImVec2(p.x + w, p.y + h), IM_COL32(60, 140, 255, 200), IM_COL32(40, 90, 200, 60), IM_COL32(40, 90, 200, 60), IM_COL32(60, 140, 255, 200));
			dl->AddRectFilled(p, ImVec2(p.x + 4.f, p.y + h), IM_COL32(255, 210, 90, static_cast<int>(200 + 55 * std::sin(t * 5.f))));
		}
		ImGui::PushFont(ps2xschrift::kopf(), h * 0.50f);
		const float th = ImGui::GetFontSize();
		dl->AddText(ImVec2(p.x + h * 0.45f, p.y + (h - th) * 0.5f), !an ? IM_COL32(110, 120, 140, 255) : f ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 215, 240, 255), text.c_str());
		ImGui::PopFont();
		return r && an;
	}
	// text that has to fit a width: shrink the font until it does
	static void textPassend(ImDrawList* dl, ImFont* f, float gr, ImVec2 p, float maxW, ImU32 c, const char* t)
	{
		ImGui::PushFont(f, gr);
		const float w = ImGui::CalcTextSize(t).x;
		if (w > maxW) { ImGui::PopFont(); ImGui::PushFont(f, gr * maxW / w); }
		dl->AddText(p, c, t);
		ImGui::PopFont();
	}

	static float rx0(ImVec2 o, float bw) { return o.x + bw * 0.57f; }
	// returns false when the screen was closed
	bool bildschirmZeichnen()
	{
		int z, cd; bool host; std::string st; std::vector<Lobby> lb; std::vector<Mitglied> mg; std::vector<Zeile> ch; int mn, mx; std::string mname, kname;
		{ std::lock_guard<std::mutex> lk(m); z = zustand; cd = countdown; host = ichHost; st = status; lb = lobbys; mg = mitglieder; ch = chat; mn = modusNr; mx = maxSp; mname = modusName; kname = karteName; }
		const ImVec2 ds = ImGui::GetIO().DisplaySize;
		// 16:9 safe area, centred (on 21:9/32:9 the sides stay free, on 4:3 it shrinks to the width)
		const float bw = std::min(ds.x, ds.y * 16.f / 9.f), bh = bw * 9.f / 16.f;
		const ImVec2 o((ds.x - bw) * 0.5f, (ds.y - bh) * 0.5f);
		const float u = bh / 100.f;   // 1 unit = 1 % of the safe area height
		ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(ds);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::Begin("##haloLobby", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const float t = static_cast<float>(ImGui::GetTime());
		// darken the game's menu behind, blue vignette like the TS2 frontend
		dl->AddRectFilledMultiColor(ImVec2(0, 0), ds, IM_COL32(4, 8, 24, 212), IM_COL32(10, 18, 48, 196), IM_COL32(6, 10, 30, 220), IM_COL32(2, 4, 14, 236));   // the TS2 backdrop shows faintly, its menu box does not distract
		// input for the own selection (counted rows of the last frame)
		{
			const bool runter = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown);
			const bool hoch = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp) || ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp);
			if (s_zeilenN > 0) { if (runter) s_wahl = (s_wahl + 1) % s_zeilenN; if (hoch) s_wahl = (s_wahl + s_zeilenN - 1) % s_zeilenN; s_wahl = std::clamp(s_wahl, 0, s_zeilenN - 1); }
			s_aktiv = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
			s_zeileNr = 0;
		}
		// moving scan line, a TS2 touch
		{ const float y = std::fmod(t * 0.08f, 1.f) * ds.y; dl->AddRectFilled(ImVec2(0, y), ImVec2(ds.x, y + 2.f), IM_COL32(90, 160, 255, 25)); }

		// ---------------- left panel ----------------
		const float lx = o.x + bw * 0.05f, lw = bw * 0.40f;
		float y = o.y + 6.f * u;
		dl->AddRectFilled(ImVec2(lx - 2.f * u, o.y + 4.f * u), ImVec2(lx + lw + 2.f * u, o.y + bh - 3.f * u), IM_COL32(6, 12, 34, 150));
		dl->AddRectFilledMultiColor(ImVec2(rx0(o, bw) - 1.f * u, o.y + 3.f * u), ImVec2(rx0(o, bw) + bw * 0.38f + 1.f * u, o.y + 7.5f * u), IM_COL32(40, 80, 160, 200), IM_COL32(20, 40, 90, 120), IM_COL32(20, 40, 90, 120), IM_COL32(40, 80, 160, 200));
		ImGui::PushFont(ps2xschrift::kopf(), 6.2f * u);
		const char* titel = z >= 5 ? tr("MATCH STARTING") : z >= 3 ? tr("ONLINE LOBBY") : tr("FIND A LOBBY");
		dl->AddText(ImVec2(lx, y), IM_COL32(240, 245, 255, 255), titel);
		ImGui::PopFont();
		y += 7.5f * u;
		ImGui::PushFont(ps2xschrift::text(), 3.0f * u);
		if (z >= 3)
		{
			std::string leiter = "-"; for (const auto& x : mg) if (x.host) leiter = x.name;
			// crown
			const ImVec2 k(lx, y + 0.4f * u); const float s = 2.2f * u;
			const ImVec2 kr[5] = {ImVec2(k.x, k.y + s), ImVec2(k.x, k.y + s * 0.25f), ImVec2(k.x + s * 0.5f, k.y + s * 0.6f), ImVec2(k.x + s, k.y + s * 0.25f), ImVec2(k.x + s, k.y + s)};
			dl->AddConcavePolyFilled(kr, 5, IM_COL32(255, 205, 80, 255));
			dl->AddText(ImVec2(lx + 3.f * u, y), IM_COL32(255, 205, 80, 255), fmt::format("{} {}", leiter, tr("is the Party Leader")).c_str());
		}
		else dl->AddText(ImVec2(lx, y), IM_COL32(255, 205, 80, 255), st.empty() ? tr("Story co-op and arcade online") : tr(st.c_str()));
		y += 4.5f * u;
		dl->AddLine(ImVec2(lx, y), ImVec2(lx + lw, y), IM_COL32(120, 170, 255, 90), 1.f);
		y += 1.5f * u;
		// status rows (label left, value right)
		auto zeile = [&](const char* k, const std::string& v, ImU32 fv) {
			dl->AddText(ImVec2(lx, y), IM_COL32(150, 170, 210, 255), tr(k));
			const float vw = ImGui::CalcTextSize(v.c_str()).x;
			dl->AddText(ImVec2(lx + lw - vw, y), fv, v.c_str());
			y += 3.6f * u; };
		if (z >= 3)
		{
			int bereit = 0; for (const auto& x : mg) bereit += x.bereit ? 1 : 0;
			if (z == 4) zeile("STARTING IN:", fmt::format("{} {}", std::max(cd, 0), tr("SECONDS")), IM_COL32(255, 230, 120, 255));
			else zeile("READY:", fmt::format("{} / {}", bereit, static_cast<int>(mg.size())), IM_COL32(255, 255, 255, 255));
			zeile("PLAYERS:", fmt::format("{} / {}", static_cast<int>(mg.size()), mx), IM_COL32(255, 255, 255, 255));
			ImGui::PushFont(ps2xschrift::text(), 2.6f * u);
			dl->AddText(ImVec2(lx, y), IM_COL32(170, 190, 225, 220), tr(st.c_str()));
			ImGui::PopFont();
			y += 4.f * u;
		}
		ImGui::PopFont();
		// playlist card (mode + map), like "SOCIAL BIG TEAM"
		if (z >= 3)
		{
			ImGui::PushFont(ps2xschrift::kopf(), 2.8f * u);
			dl->AddText(ImVec2(lx, y), IM_COL32(220, 230, 255, 255), mn == 0 ? tr("STORY CO-OP") : tr("ARCADE ONLINE"));
			ImGui::PopFont();
			y += 4.f * u;
			const ImVec2 a(lx, y), b(lx + lw, y + 22.f * u);
			// image area: era-tinted gradient with grid and a big emblem-like mode icon
			const unsigned hk = static_cast<unsigned>(std::hash<std::string>{}(kname + mname));
			const ImU32 c1 = farbeAus(kname + mname, 55), c2 = IM_COL32(8, 12, 30, 255);
			dl->AddRectFilledMultiColor(a, b, c1, c2, c2, c1);
			for (int i = 1; i < 12; ++i) { const float gx = a.x + (b.x - a.x) * i / 12.f; dl->AddLine(ImVec2(gx, a.y), ImVec2(gx, b.y), IM_COL32(255, 255, 255, 12), 1.f); }
			for (int i = 1; i < 6; ++i) { const float gy = a.y + (b.y - a.y) * i / 6.f; dl->AddLine(ImVec2(a.x, gy), ImVec2(b.x, gy), IM_COL32(255, 255, 255, 12), 1.f); }
			emblem(dl, ImVec2(a.x + 11.f * u, (a.y + b.y) * 0.5f), 8.f * u, mname + std::to_string(hk % 7));
			std::string grossName = mn == 0 ? std::string(tr("THE STORY")) : kname; for (char& c : grossName) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			textPassend(dl, ps2xschrift::kopf(), 4.4f * u, ImVec2(a.x + 22.f * u, a.y + 6.f * u), (b.x - a.x) - 24.f * u, IM_COL32(255, 255, 255, 240), grossName.c_str());
			ImGui::PushFont(ps2xschrift::text(), 2.8f * u);
			dl->AddText(ImVec2(a.x + 22.f * u, a.y + 12.f * u), IM_COL32(200, 220, 255, 230), mn == 0 ? tr("Cortez and Hart, all ten missions") : fmt::format("{} {}", mx, tr("players max")).c_str());
			ImGui::PopFont();
			dl->AddRect(a, b, IM_COL32(140, 190, 255, 160), 0.f, 1.5f);
			y = b.y + 1.2f * u;
			ImGui::PushFont(ps2xschrift::text(), 3.0f * u);
			dl->AddText(ImVec2(lx, y), IM_COL32(240, 245, 255, 255), mn == 0 ? tr("Story Co-op, mission picked in game") : fmt::format("{} {} {}", mname, tr("on"), kname).c_str());
			ImGui::PopFont();
			y += 5.f * u;
		}
		// actions
		ImGui::SetCursorScreenPos(ImVec2(lx, y));
		const float ah = 4.6f * u;
		bool zu = false;
		if (z <= 1)
		{
			if (aktionZeile("##on", z == 1 ? tr("Connecting ...") : tr("Go Online"), lw, ah, z == 0)) befehl("connect");
			ImGui::SetItemDefaultFocus();
		}
		else if (z == 2)
		{
			if (aktionZeile("##neu", tr("Create Lobby"), lw, ah)) befehl("create");
			ImGui::SetItemDefaultFocus();
			for (const auto& l : lb)
				if (aktionZeile(("##j" + l.session).c_str(), fmt::format("{}   {} {}/{}   {} ms", tr("Join"), l.host, l.spieler, 2, std::max(l.ping, 0)), lw, ah, true)) befehl("join " + l.session);
			if (lb.empty()) { ImGui::PushFont(ps2xschrift::text(), 2.8f * u); ImGui::SetCursorScreenPos(ImVec2(lx + 2.f * u, ImGui::GetCursorScreenPos().y + 1.f * u)); ImGui::TextColored(ImVec4(0.6f, 0.7f, 0.85f, 1.f), "%s", tr("No open lobby yet. Create one and invite a friend.")); ImGui::PopFont(); }
		}
		else if (z == 3)
		{
			bool ich = false; for (const auto& x : mg) if (!x.host) ich = ich || x.bereit;
			if (host)
			{
				bool alle = mg.size() >= 2; for (const auto& x : mg) alle = alle && x.bereit;
				if (aktionZeile("##start", mn == 0 ? tr("Start Co-op") : tr("Start Match"), lw, ah, alle)) befehl("start");
				ImGui::SetItemDefaultFocus();
				if (aktionZeile("##mode", fmt::format("{}: {}", tr("Change Mode"), mname), lw, ah)) befehl("mode");
				if (aktionZeile("##map", fmt::format("{}: {}", tr("Change Map"), mn == 0 ? std::string("-") : kname), lw, ah, mn != 0)) befehl("map");
			}
			else
			{
				if (aktionZeile("##ready", ich ? tr("Not Ready") : tr("Ready"), lw, ah)) befehl(ich ? "ready 0" : "ready 1");
				ImGui::SetItemDefaultFocus();
			}
			{
				const int vor = s_zeileNr;
				if (aktionZeile("##figur", fmt::format("{}: {}", tr("Character"), meineFigur), lw, ah)) befehl("figur +");
				if (s_wahl == vor && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow))) befehl("figur -");
				if (s_wahl == vor && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_RightArrow))) befehl("figur +");
			}
			if (aktionZeile("##leave", tr("Leave Lobby"), lw, ah)) befehl("leave");
		}
		s_zeilenN = s_zeileNr;
		// footer button hints
		{
			const float fy = o.y + bh - 6.f * u;
			ImGui::PushFont(ps2xschrift::text(), 3.0f * u);
			tasteSymbol(dl, ImVec2(lx + 1.4f * u, fy + 1.6f * u), 1.4f * u, 0);
			dl->AddText(ImVec2(lx + 3.6f * u, fy), IM_COL32(230, 235, 250, 255), tr("Select"));
			tasteSymbol(dl, ImVec2(lx + 16.f * u, fy + 1.6f * u), 1.4f * u, 1);
			dl->AddText(ImVec2(lx + 18.2f * u, fy), IM_COL32(230, 235, 250, 255), tr("Back"));
			ImGui::PopFont();
		}

		// ---------------- right panel: roster ----------------
		const float rx = o.x + bw * 0.57f, rw = bw * 0.38f;
		float ry = o.y + 8.f * u;
		ImGui::PushFont(ps2xschrift::text(), 3.0f * u);
		if (z >= 3)
		{
			dl->AddText(ImVec2(rx + rw * 0.35f, ry - 4.f * u), IM_COL32(220, 230, 255, 255), fmt::format("{} {}", static_cast<int>(mg.size()), tr("players")).c_str());
			const float zh = 6.4f * u;
			const int slots = std::max(mx, static_cast<int>(mg.size()));
			for (int i = 0; i < slots; ++i)
			{
				const ImVec2 a(rx, ry), b(rx + rw, ry + zh - 0.5f * u);
				if (i < static_cast<int>(mg.size()))
				{
					const Mitglied& x = mg[static_cast<size_t>(i)];
					const bool rot = teamModus(mn) && (i % 2 == 1);
					const ImU32 c1 = rot ? IM_COL32(150, 30, 40, 230) : IM_COL32(30, 70, 150, 230), c2 = rot ? IM_COL32(90, 15, 25, 200) : IM_COL32(15, 35, 90, 200);
					dl->AddRectFilledMultiColor(a, b, c1, c2, c2, c1);
					dl->AddRect(a, b, x.bereit ? IM_COL32(120, 255, 150, 150) : IM_COL32(255, 255, 255, 40), 0.f, 1.f);
					emblem(dl, ImVec2(a.x + zh * 0.5f, a.y + zh * 0.47f), zh * 0.38f, x.name);
					ImGui::PushFont(ps2xschrift::text(), 3.1f * u);
					dl->AddText(ImVec2(a.x + zh * 1.05f, a.y + 0.2f * u), IM_COL32(255, 255, 255, 255), x.name.c_str());
					ImGui::PopFont();
					ImGui::PushFont(ps2xschrift::text(), 2.0f * u);
					dl->AddText(ImVec2(a.x + zh * 1.05f, a.y + 3.6f * u), ps2xRangFarbe(x.level), fmt::format("{}   {}  {} {}", x.figur, ps2xRang(x.level), tr("Level"), x.level).c_str());
					ImGui::PopFont();
					// right side: host crown / ready tick, rank chevrons, ping bars
					float px = b.x - 3.f * u;
					pingBalken(dl, ImVec2(px - 1.5f * u, a.y + 1.4f * u), 2.4f * u, x.ping);
					px -= 4.5f * u;
					rangZeichen(dl, ImVec2(px - 2.f * u, a.y + 1.f * u), 2.6f * u, x.level);
					px -= 5.f * u;
					if (x.host) { const ImVec2 k(px - 2.f * u, a.y + 1.4f * u); const float s = 2.2f * u; const ImVec2 kr[5] = {ImVec2(k.x, k.y + s), ImVec2(k.x, k.y + s * 0.25f), ImVec2(k.x + s * 0.5f, k.y + s * 0.6f), ImVec2(k.x + s, k.y + s * 0.25f), ImVec2(k.x + s, k.y + s)}; dl->AddConcavePolyFilled(kr, 5, IM_COL32(255, 205, 80, 255)); }
					else if (x.bereit) { const ImVec2 k(px - 2.f * u, a.y + 2.6f * u); dl->AddLine(k, ImVec2(k.x + 0.8f * u, k.y + 0.9f * u), IM_COL32(120, 255, 150, 255), 2.5f); dl->AddLine(ImVec2(k.x + 0.8f * u, k.y + 0.9f * u), ImVec2(k.x + 2.4f * u, k.y - 1.f * u), IM_COL32(120, 255, 150, 255), 2.5f); }
				}
				else
				{
					dl->AddRectFilled(a, b, IM_COL32(20, 26, 44, 150));
					dl->AddRect(a, b, IM_COL32(255, 255, 255, 25), 0.f, 1.f);
					const float al = 0.5f + 0.25f * std::sin(t * 2.f + i);
					dl->AddText(ImVec2(a.x + zh * 1.05f, a.y + 1.2f * u), IM_COL32(150, 170, 210, static_cast<int>(255 * al)), tr("Open slot"));
				}
				ry += zh;
			}
			// last chat lines under the roster, small and faint like Halo's voice indicators
			ry += 2.f * u;
			ImGui::PushFont(ps2xschrift::text(), 2.4f * u);
			const size_t ab = ch.size() > 4 ? ch.size() - 4 : 0;
			for (size_t i = ab; i < ch.size(); ++i)
			{
				std::string zl = ch[i].name == "*" ? std::string(tr(ch[i].text.c_str())) : ch[i].name + ": " + ch[i].text;
				dl->AddText(ImVec2(rx, ry), ch[i].name == "*" ? IM_COL32(140, 170, 220, 200) : IM_COL32(230, 235, 250, 230), zl.c_str());
				ry += 3.f * u;
			}
			ImGui::PopFont();
		}
		else
		{
			// browsing: a big hint card on the right
			ImGui::PushFont(ps2xschrift::kopf(), 3.4f * u);
			dl->AddText(ImVec2(rx, ry), IM_COL32(220, 230, 255, 255), tr("HOW IT WORKS"));
			ImGui::PopFont();
			ry += 6.f * u;
			const char* kInfo[] = {"Create a lobby or join one from the list.", "Story Co-op: two players, Cortez and Hart.", "Arcade: Deathmatch, Capture the Bag and more, up to 8.", "Everyone plays on his own PC, no port forwarding."};
			for (const char* s : kInfo) { dl->AddCircleFilled(ImVec2(rx + 0.8f * u, ry + 1.6f * u), 0.5f * u, IM_COL32(255, 205, 80, 255)); dl->AddText(ImVec2(rx + 2.5f * u, ry), IM_COL32(210, 220, 245, 240), tr(s)); ry += 4.2f * u; }
		}
		ImGui::PopFont();
		// back: circle/triangle or Escape closes the screen (the game's Online+ menu is behind it)
		if (z != 4 && (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))) zu = true;
		if (z >= 5) zu = true;   // arcade match: the game's menus are driven now (lobby plan), the screen steps aside
		ImGui::End();
		ImGui::PopStyleVar();
		return !zu;
	}
	// ===================== the lobby screen inside the game (TS2 frontend look) =====================
	// The game shows its own screen (animated backdrop, banner "Online Lobby", footer "X Select / triangle Back");
	// this draws the two lobby boxes into the game picture, in the style of the TS2 menu boxes: deep indigo glass,
	// rounded corners, a light blue glowing rim, the light blue selection band and lavender text of the game's menus.
	// Layout follows Halo 3's lobby (party on the right, playlist and actions on the left), sized from the game picture.
	static void ts2Box(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float t)
	{
		dl->AddRectFilledMultiColor(ImVec2(a.x + r * 0.3f, a.y + r * 0.3f), ImVec2(b.x - r * 0.3f, b.y - r * 0.3f), IM_COL32(26, 20, 62, 236), IM_COL32(34, 26, 78, 236), IM_COL32(16, 12, 40, 240), IM_COL32(12, 10, 32, 240));
		dl->AddRectFilled(a, b, IM_COL32(18, 14, 46, 120), r);
		const float puls = 0.75f + 0.25f * std::sin(t * 1.6f);
		for (int i = 4; i >= 1; --i) dl->AddRect(ImVec2(a.x - i, a.y - i), ImVec2(b.x + i, b.y + i), IM_COL32(80, 140, 255, static_cast<int>(28 * puls / i)), r + i, 3.0f);
		dl->AddRect(a, b, IM_COL32(120, 170, 255, static_cast<int>(230 * puls)), r, 2.2f);
		dl->AddRect(ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3), IM_COL32(70, 110, 220, 90), r - 2, 1.0f);
	}
	static bool ts2Zeile(const char* id, const std::string& text, float x, float y, float w, float h, bool an = true)
	{
		ImDrawList* dl = ImGui::GetWindowDrawList();
		ImGui::SetCursorScreenPos(ImVec2(x, y));
		const int nr = s_zeileNr++;
		ImGui::BeginDisabled(!an);
		const bool klick = ImGui::InvisibleButton(id, ImVec2(w, h));
		ImGui::EndDisabled();
		if (ImGui::IsItemHovered() && an) s_wahl = nr;
		const bool f = s_wahl == nr;
		if (f)   // the game's selection band: light blue, brighter in the middle
		{
			dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + w * 0.5f, y + h), IM_COL32(40, 60, 150, 120), IM_COL32(70, 100, 210, 220), IM_COL32(70, 100, 210, 220), IM_COL32(40, 60, 150, 120));
			dl->AddRectFilledMultiColor(ImVec2(x + w * 0.5f, y), ImVec2(x + w, y + h), IM_COL32(70, 100, 210, 220), IM_COL32(40, 60, 150, 120), IM_COL32(40, 60, 150, 120), IM_COL32(70, 100, 210, 220));
		}
		ImGui::PushFont(ps2xschrift::kopf(), h * 0.56f);
		const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
		dl->AddText(ImVec2(x + (w - ts.x) * 0.5f, y + (h - ts.y) * 0.5f), !an ? IM_COL32(110, 105, 140, 255) : f ? IM_COL32(150, 220, 255, 255) : IM_COL32(225, 220, 245, 255), text.c_str());
		ImGui::PopFont();
		return (klick || (f && s_aktiv)) && an;
	}

	void ts2LobbyZeichnen()
	{
		int z, cd; bool host; std::string st; std::vector<Lobby> lb; std::vector<Mitglied> mg; std::vector<Zeile> ch; int mn, mx; std::string mname, kname, figur;
		bool vAn; int vSek, vMeine, vN[3]; std::string vText[3];
		{ std::lock_guard<std::mutex> lk(m); z = zustand; cd = countdown; host = ichHost; st = status; lb = lobbys; mg = mitglieder; ch = chat; mn = modusNr; mx = maxSp; mname = modusName; kname = karteName; figur = meineFigur;
		  vAn = voteAn; vSek = voteSek; vMeine = voteMeine; for (int i = 0; i < 3; ++i) { vN[i] = voteN[i]; vText[i] = voteText[i]; } }
		const ImGuiIO& io = ImGui::GetIO();
		// the game picture in the window
		float r4[4] = {0, 0, 0, 0}; ps2xSpielRectFest(r4);
		const float ww = g_gs_device ? static_cast<float>(g_gs_device->GetWindowWidth()) : io.DisplaySize.x;
		const float sk = ww > 0.0f ? io.DisplaySize.x / ww : 1.0f;
		ImVec2 go(0, 0), gs = io.DisplaySize;
		if (r4[2] - r4[0] > 16.0f && r4[3] - r4[1] > 16.0f) { go = ImVec2(r4[0] * sk, r4[1] * sk); gs = ImVec2((r4[2] - r4[0]) * sk, (r4[3] - r4[1]) * sk); }
		// the frontend's own area: 4:3 menus centred, on wide pictures the boxes may use up to 16:9
		const float bw = std::min(gs.x, gs.y * 16.f / 9.f) * 0.94f, u = gs.y / 100.f;
		const float x0 = go.x + (gs.x - bw) * 0.5f;
		const float top = go.y + gs.y * 0.215f, unten = go.y + gs.y * 0.885f;   // below the banner, above the footer bar
		ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(io.DisplaySize);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::Begin("##ts2Lobby", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
		ImDrawList* dl = ImGui::GetWindowDrawList();
		const float t = static_cast<float>(ImGui::GetTime());
		// selection input (own rows)
		{
			const bool runter = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyPressed(ImGuiKey_DownArrow);
			const bool hoch = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp) || ImGui::IsKeyPressed(ImGuiKey_UpArrow);
			if (s_zeilenN > 0) { if (runter) s_wahl = (s_wahl + 1) % s_zeilenN; if (hoch) s_wahl = (s_wahl + s_zeilenN - 1) % s_zeilenN; s_wahl = std::clamp(s_wahl, 0, s_zeilenN - 1); }
			s_aktiv = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
			s_zeileNr = 0;
		}
		const float rad = 2.2f * u;
		// ---------------- left box: party, status, playlist, actions ----------------
		const ImVec2 la(x0, top), lbx(x0 + bw * 0.47f, unten);
		ts2Box(dl, la, lbx, rad, t);
		const float lx = la.x + 2.2f * u, lw = (lbx.x - la.x) - 4.4f * u;
		float y = la.y + 1.8f * u;
		ImGui::PushFont(ps2xschrift::text(), 2.9f * u);
		auto zeile = [&](const char* k, const std::string& v, ImU32 fv) {
			dl->AddText(ImVec2(lx, y), IM_COL32(160, 170, 225, 255), tr(k));
			const float vw = ImGui::CalcTextSize(v.c_str()).x; dl->AddText(ImVec2(lx + lw - vw, y), fv, v.c_str()); y += 3.5f * u; };
		if (z >= 3)
		{
			std::string leiter = "-"; for (const auto& x : mg) if (x.host) leiter = x.name;
			const ImVec2 k(lx, y + 0.5f * u); const float s = 2.0f * u;
			const ImVec2 kr[5] = {ImVec2(k.x, k.y + s), ImVec2(k.x, k.y + s * 0.25f), ImVec2(k.x + s * 0.5f, k.y + s * 0.6f), ImVec2(k.x + s, k.y + s * 0.25f), ImVec2(k.x + s, k.y + s)};
			dl->AddConcavePolyFilled(kr, 5, IM_COL32(255, 205, 80, 255));
			dl->AddText(ImVec2(lx + 2.8f * u, y), IM_COL32(255, 205, 80, 255), fmt::format("{} {}", leiter, tr("is the Party Leader")).c_str());
			y += 4.2f * u;
			int bereit = 0; for (const auto& x : mg) bereit += x.bereit ? 1 : 0;
			if (z == 4) zeile("STARTING IN:", fmt::format("{} {}", std::max(cd, 0), tr("SECONDS")), IM_COL32(255, 230, 120, 255));
			else zeile("READY:", fmt::format("{} / {}", bereit, static_cast<int>(mg.size())), IM_COL32(240, 240, 255, 255));
			zeile("PLAYERS:", fmt::format("{} / {}", static_cast<int>(mg.size()), mx), IM_COL32(240, 240, 255, 255));
		}
		else
		{
			dl->AddText(ImVec2(lx, y), IM_COL32(255, 205, 80, 255), st.empty() ? tr("Story co-op and arcade online") : tr(st.c_str()));
			y += 4.2f * u;
		}
		ImGui::PopFont();
		dl->AddLine(ImVec2(lx, y), ImVec2(lx + lw, y), IM_COL32(110, 150, 255, 110), 1.f);
		y += 1.4f * u;
		// playlist card
		if (z >= 3)
		{
			const ImVec2 a(lx, y), b(lx + lw, y + 15.f * u);
			const ImU32 c1 = farbeAus(kname + mname, 60), c2 = IM_COL32(14, 10, 36, 255);
			dl->AddRectFilledMultiColor(a, b, c1, c2, c2, c1);
			for (int i = 1; i < 10; ++i) { const float gx = a.x + (b.x - a.x) * i / 10.f; dl->AddLine(ImVec2(gx, a.y), ImVec2(gx, b.y), IM_COL32(255, 255, 255, 10), 1.f); }
			emblem(dl, ImVec2(a.x + 7.5f * u, (a.y + b.y) * 0.5f), 5.6f * u, mname + "*");
			std::string gross = mn == 0 ? std::string(tr("THE STORY")) : kname; for (char& c : gross) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			textPassend(dl, ps2xschrift::kopf(), 3.6f * u, ImVec2(a.x + 15.f * u, a.y + 3.6f * u), (b.x - a.x) - 16.f * u, IM_COL32(255, 255, 255, 245), gross.c_str());
			textPassend(dl, ps2xschrift::text(), 2.7f * u, ImVec2(a.x + 15.f * u, a.y + 8.6f * u), (b.x - a.x) - 16.f * u, IM_COL32(190, 205, 255, 235),
				(mn == 0 ? std::string(tr("Story Co-op, mission picked in game")) : fmt::format("{} {} {}", mname, tr("on"), kname)).c_str());
			dl->AddRect(a, b, IM_COL32(120, 170, 255, 150), 0.f, 1.2f);
			y = b.y + 1.6f * u;
		}
		// actions as TS2 menu rows
		const float ah = 4.3f * u;
		if (z <= 1) { if (ts2Zeile("##on", z == 1 ? tr("Connecting ...") : tr("Go Online"), lx, y, lw, ah, z == 0)) befehl("connect"); y += ah; }
		else if (z == 2)
		{
			if (ts2Zeile("##neu", tr("Create Lobby"), lx, y, lw, ah)) befehl("create");
			y += ah;
			for (const auto& l : lb) { if (y > unten - ah * 2.f) break; if (ts2Zeile(("##j" + l.session).c_str(), fmt::format("{}  {}  {}/{}  {} ms", tr("Join"), l.host, l.spieler, 2, std::max(l.ping, 0)), lx, y, lw, ah)) befehl("join " + l.session); y += ah; }
			if (lb.empty()) { ImGui::PushFont(ps2xschrift::text(), 2.6f * u); const char* hint = tr("No open lobby yet. Create one and invite a friend."); const float tw = ImGui::CalcTextSize(hint).x; dl->AddText(ImVec2(lx + (lw - tw) * 0.5f, y + 1.f * u), IM_COL32(170, 175, 220, 230), hint); ImGui::PopFont(); y += ah; }
		}
		else if (z == 3)
		{
			bool ich = false; for (const auto& x : mg) if (!x.host) ich = ich || x.bereit;
			if (host)
			{
				bool alle = mg.size() >= 2; for (const auto& x : mg) alle = alle && x.bereit;
				if (ts2Zeile("##start", mn == 0 ? tr("Start Co-op") : tr("Start Match"), lx, y, lw, ah, alle)) befehl("start"); y += ah;
				if (ts2Zeile("##mode", fmt::format("{}: {}", tr("Mode"), mname), lx, y, lw, ah)) befehl("mode"); y += ah;
				if (ts2Zeile("##map", fmt::format("{}: {}", tr("Map"), mn == 0 ? std::string("-") : kname), lx, y, lw, ah, mn != 0)) befehl("map"); y += ah;
			}
			else { if (ts2Zeile("##ready", ich ? tr("Not Ready") : tr("Ready"), lx, y, lw, ah)) befehl(ich ? "ready 0" : "ready 1"); y += ah; }
			if (host && mn != 0) { if (ts2Zeile("##vote", fmt::format("{}: {}", tr("Map Vote"), vAn ? tr("On") : tr("Off")), lx, y, lw, ah)) befehl("votetoggle"); y += ah; }
			const int vor = s_zeileNr;
			if (ts2Zeile("##figur", fmt::format("{}: {}", tr("Character"), figur), lx, y, lw, ah)) befehl("figur +"); y += ah;
			if (s_wahl == vor && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow))) befehl("figur -");
			if (s_wahl == vor && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_RightArrow))) befehl("figur +");
			if (ts2Zeile("##leave", tr("Leave Lobby"), lx, y, lw, ah)) befehl("leave"); y += ah;
		}
		else if (z == 8)
		{
			// map vote: three mode/map pairs, votes as gold bars, own vote marked, seconds left
			ImGui::PushFont(ps2xschrift::kopf(), 2.9f * u);
			const std::string kopf = fmt::format("{}   {}", tr("VOTE FOR THE NEXT MATCH"), vSek);
			const float tw = ImGui::CalcTextSize(kopf.c_str()).x; dl->AddText(ImVec2(lx + (lw - tw) * 0.5f, y), IM_COL32(255, 215, 110, 255), kopf.c_str());
			ImGui::PopFont();
			y += 4.2f * u;
			int ges = 0; for (int i = 0; i < 3; ++i) ges += vN[i];
			for (int i = 0; i < 3; ++i)
			{
				const ImVec2 a(lx, y);
				if (ts2Zeile(("##v" + std::to_string(i)).c_str(), vText[i], lx, y, lw, ah)) befehl("vote " + std::to_string(i));
				const float anteil = ges > 0 ? static_cast<float>(vN[i]) / static_cast<float>(ges) : 0.f;
				dl->AddRectFilled(ImVec2(a.x, a.y + ah - 0.5f * u), ImVec2(a.x + lw * anteil, a.y + ah - 0.1f * u), IM_COL32(255, 200, 80, 230));
				ImGui::PushFont(ps2xschrift::text(), 2.4f * u);
				const std::string sn = fmt::format("{}", vN[i]); dl->AddText(ImVec2(a.x + lw - ImGui::CalcTextSize(sn.c_str()).x - 0.6f * u, a.y + 0.8f * u), IM_COL32(255, 215, 110, 255), sn.c_str());
				ImGui::PopFont();
				if (vMeine == i) dl->AddCircleFilled(ImVec2(a.x + 1.2f * u, a.y + ah * 0.5f), 0.6f * u, IM_COL32(255, 215, 110, 255));
				y += ah;
			}
		}
		else if (z >= 4)
		{
			ImGui::PushFont(ps2xschrift::kopf(), 4.0f * u);
			const std::string s2 = z == 4 ? fmt::format("{} {}", tr("STARTING IN"), std::max(cd, 0)) : std::string(tr("MATCH STARTING"));
			const float tw = ImGui::CalcTextSize(s2.c_str()).x; dl->AddText(ImVec2(lx + (lw - tw) * 0.5f, y + 1.f * u), IM_COL32(255, 220, 120, 255), s2.c_str());
			ImGui::PopFont();
		}
		s_zeilenN = s_zeileNr;

		// ---------------- right box: the party ----------------
		const ImVec2 ra(x0 + bw * 0.50f, top), rb(x0 + bw, unten);
		ts2Box(dl, ra, rb, rad, t);
		const float rx = ra.x + 1.8f * u, rw = (rb.x - ra.x) - 3.6f * u;
		float ry = ra.y + 1.6f * u;
		ImGui::PushFont(ps2xschrift::kopf(), 2.8f * u);
		{
			const std::string kopf = z >= 3 ? fmt::format("{}  {} / {}", tr("PLAYERS"), static_cast<int>(mg.size()), mx) : std::string(tr("HOW IT WORKS"));
			const float tw = ImGui::CalcTextSize(kopf.c_str()).x;
			dl->AddText(ImVec2(rx + (rw - tw) * 0.5f, ry), IM_COL32(150, 220, 255, 255), kopf.c_str());
		}
		ImGui::PopFont();
		ry += 4.4f * u;
		if (z >= 3)
		{
			const int slots = std::max(mx, static_cast<int>(mg.size()));
			const float verf = (unten - 1.6f * u) - ry - (ch.empty() ? 0.f : 8.f * u);
			const float zh = std::min(6.0f * u, verf / static_cast<float>(std::max(slots, 1)));
			for (int i = 0; i < slots; ++i)
			{
				const ImVec2 a(rx, ry + 0.25f * zh * 0.1f), b(rx + rw, ry + zh - 0.35f * u);
				if (i < static_cast<int>(mg.size()))
				{
					const Mitglied& x = mg[static_cast<size_t>(i)];
					const bool rot = teamModus(mn) && (i % 2 == 1);
					dl->AddRectFilledMultiColor(a, b, rot ? IM_COL32(120, 30, 60, 220) : IM_COL32(50, 60, 150, 220), rot ? IM_COL32(70, 16, 40, 160) : IM_COL32(30, 34, 100, 160),
						rot ? IM_COL32(70, 16, 40, 160) : IM_COL32(30, 34, 100, 160), rot ? IM_COL32(120, 30, 60, 220) : IM_COL32(50, 60, 150, 220));
					if (x.bereit) dl->AddRect(a, b, IM_COL32(130, 255, 170, 170), 0.f, 1.2f);
					emblem(dl, ImVec2(a.x + zh * 0.5f, (a.y + b.y) * 0.5f), zh * 0.36f, x.name);
					ImGui::PushFont(ps2xschrift::text(), std::min(3.0f * u, zh * 0.48f));
					dl->AddText(ImVec2(a.x + zh * 1.02f, a.y + zh * 0.02f), IM_COL32(245, 245, 255, 255), x.name.c_str());
					ImGui::PopFont();
					ImGui::PushFont(ps2xschrift::text(), std::min(2.0f * u, zh * 0.33f));
					dl->AddText(ImVec2(a.x + zh * 1.02f, a.y + zh * 0.52f), ps2xRangFarbe(x.level), fmt::format("{}   {} {}", x.figur, ps2xRang(x.level), x.level).c_str());
					ImGui::PopFont();
					float px = b.x - 1.2f * u - 2.4f * u;
					pingBalken(dl, ImVec2(px, a.y + zh * 0.22f), std::min(2.4f * u, zh * 0.45f), x.ping);
					px -= 4.f * u;
					rangZeichen(dl, ImVec2(px, a.y + zh * 0.15f), std::min(2.6f * u, zh * 0.5f), x.level);
					px -= 3.4f * u;
					if (x.host) { const ImVec2 k(px, a.y + zh * 0.25f); const float s = std::min(2.2f * u, zh * 0.4f); const ImVec2 kr[5] = {ImVec2(k.x, k.y + s), ImVec2(k.x, k.y + s * 0.25f), ImVec2(k.x + s * 0.5f, k.y + s * 0.6f), ImVec2(k.x + s, k.y + s * 0.25f), ImVec2(k.x + s, k.y + s)}; dl->AddConcavePolyFilled(kr, 5, IM_COL32(255, 205, 80, 255)); }
					else if (x.bereit) { const ImVec2 k(px, a.y + zh * 0.45f); dl->AddLine(k, ImVec2(k.x + 0.8f * u, k.y + 0.9f * u), IM_COL32(130, 255, 170, 255), 2.5f); dl->AddLine(ImVec2(k.x + 0.8f * u, k.y + 0.9f * u), ImVec2(k.x + 2.4f * u, k.y - 1.f * u), IM_COL32(130, 255, 170, 255), 2.5f); }
				}
				else
				{
					dl->AddRectFilled(a, b, IM_COL32(24, 20, 56, 170));
					ImGui::PushFont(ps2xschrift::text(), std::min(2.6f * u, zh * 0.42f));
					dl->AddText(ImVec2(a.x + zh * 1.02f, a.y + zh * 0.22f), IM_COL32(150, 150, 210, static_cast<int>(255 * (0.55f + 0.2f * std::sin(t * 2.f + i)))), tr("Open slot"));
					ImGui::PopFont();
				}
				ry += zh;
			}
			ry += 1.f * u;
			ImGui::PushFont(ps2xschrift::text(), 2.3f * u);
			const size_t ab = ch.size() > 3 ? ch.size() - 3 : 0;
			for (size_t i = ab; i < ch.size(); ++i)
			{
				if (ry > unten - 3.f * u) break;
				std::string zl = ch[i].name == "*" ? std::string(tr(ch[i].text.c_str())) : ch[i].name + ": " + ch[i].text;
				for (const char* sx : {" joined the lobby", " left", " lost connection"}) { const size_t n = std::strlen(sx); if (ch[i].name == "*" && ch[i].text.size() > n && ch[i].text.compare(ch[i].text.size() - n, n, sx) == 0) zl = ch[i].text.substr(0, ch[i].text.size() - n) + tr(sx); }
				dl->AddText(ImVec2(rx, ry), ch[i].name == "*" ? IM_COL32(150, 170, 230, 210) : IM_COL32(230, 230, 250, 235), zl.c_str());
				ry += 2.9f * u;
			}
			ImGui::PopFont();
		}
		else
		{
			ImGui::PushFont(ps2xschrift::text(), 2.7f * u);
			const char* kInfo[] = {"Create a lobby or join one from the list.", "Story Co-op: two players, Cortez and Hart.", "Arcade: Deathmatch, Capture the Bag and more, up to 8.", "Everyone plays on his own PC, no port forwarding."};
			for (const char* s : kInfo) { dl->AddCircleFilled(ImVec2(rx + 0.8f * u, ry + 1.5f * u), 0.45f * u, IM_COL32(255, 205, 80, 255)); textPassend(dl, ps2xschrift::text(), 2.7f * u, ImVec2(rx + 2.4f * u, ry), rw - 2.6f * u, IM_COL32(215, 215, 245, 240), tr(s)); ry += 4.4f * u; }
			ImGui::PopFont();
		}
		ImGui::End();
		ImGui::PopStyleVar();
	}
}
static bool s_onlineTabWaehlen = false;
static bool s_opTabWaehlen = false;   // open the menu on the Online+ page
static bool s_hubModus = false;       // menu shows the Online+ hub (opened from the game's main menu item)
// Level order of the Arcade Custom list (index = how often the macro presses down)
static const char* kBotKarten[] = {"Mexican Mission", "Ice Station", "Hospital", "Training Ground", "Aztec", "Scrapyard *", "Nightclub *", "Hangar *",
	"Robot Factory *", "Ufopia *", "Chinese *", "Chasm *", "Streets *", "Compound *", "Site *", "Circus *"};
static const int kBotKartenN = 16;
// Capture the Bag has its own (shorter) level list in the game
static const char* kBotKartenCtb[] = {"Mexican Mission", "Ice Station", "Training Ground", "Hangar *", "Streets *"};
static const int kBotKartenCtbN = 5;
// the game's bot presets (Setup Bots -> Current Bot Set), in their order
static const char* kBotSets[] = {"Recommended", "Misfits", "Freaks", "The Living Dead", "Lovely Ladies", "Military", "Classic", "Leads", "Sidekicks"};
static const int kBotSetsN = 9;
	// ---------- Online: server browser (TS2 online multiplayer, see server/ in the port repository) ----------
	// List: community server list (GitHub, PS2XGS_SERVERLISTE) + own favourites. Every server answers a short
	// UDP query "T2IN"+nonce with name, players, password flag and message; the ping comes from that too.
	// The game side (runtime) reads online_server/online_name/online_passwort from the settings file when the
	// network starts (Arcade -> Network). PS2XGS_ONLINE=1 (TS2 start script) turns the tab on.
	namespace online
	{
		struct Eintrag
		{
			std::string adresse, name, motd;
			int spieler = -1, max = 0, ping = -1, proto = 0;
			bool pw = false, fav = false, antwort = false, lan = false;
		};
		std::mutex om;
		std::vector<Eintrag> liste;
		std::atomic<bool> laeuft{false};
		std::string meldung = "Not refreshed yet";
		std::string spielStatus;            // from the runtime (ps2xgs_online_status)
		std::atomic<bool> oeffnen{false};   // Runtime: the game reached the network configuration -> show the browser
		bool vonSpielGeoeffnet = false;
		int auswahl = -1;
		char eingabe[128] = "";
		char pwEingabe[64] = "";
		char nameEingabe[32] = "";
		std::string pwFuer;
		bool nurFrei = false, nurOffen = false, nurFav = false;

		bool aktiv() { const char* e = std::getenv("PS2XGS_ONLINE"); return e && *e == '1'; }
		const char* listenUrl() { return envOr("PS2XGS_SERVERLISTE", "https://raw.githubusercontent.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/main/server/servers.txt"); }

		std::vector<std::string> teilen(const std::string& s, char t)
		{
			std::vector<std::string> v;
			std::string cur;
			for (char ch : s)
			{
				if (ch == t) { if (!cur.empty()) v.push_back(cur); cur.clear(); }
				else if (ch != ' ' && ch != '\t' && ch != '\r') cur.push_back(ch);
			}
			if (!cur.empty()) v.push_back(cur);
			return v;
		}

		// "host[:port]" -> Abfrage per UDP; Ergebnis in e (Ping in ms)
		void abfragen(std::vector<Eintrag>& v)
		{
#ifdef _WIN32
			static bool wsa = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
			(void)wsa;
#endif
			struct Offen { size_t i; int fd; std::chrono::steady_clock::time_point t0; uint32_t nonce; };
			std::vector<Offen> offen;
			for (size_t i = 0; i < v.size(); ++i)
			{
				std::string h = v[i].adresse, port = "27713";
				if (!h.empty() && h[0] == '[' && h.find(']') != std::string::npos)
				{
					const size_t e = h.find(']');
					if (e + 1 < h.size() && h[e + 1] == ':') port = h.substr(e + 2);
					h = h.substr(1, e - 1);
				}
				else if (std::count(h.begin(), h.end(), ':') == 1)
				{
					port = h.substr(h.find(':') + 1);
					h = h.substr(0, h.find(':'));
				}
				addrinfo hint{}, *res = nullptr;
				hint.ai_family = AF_UNSPEC;
				hint.ai_socktype = SOCK_DGRAM;
				if (getaddrinfo(h.c_str(), port.c_str(), &hint, &res) != 0 || !res) continue;
				const int fd = static_cast<int>(socket(res->ai_family, SOCK_DGRAM, 0));
				if (fd < 0) { freeaddrinfo(res); continue; }
				const uint32_t nonce = static_cast<uint32_t>(i * 2654435761u) ^ static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
				char q[8] = {'T', '2', 'I', 'N'};
				std::memcpy(q + 4, &nonce, 4);
				const auto t0 = std::chrono::steady_clock::now();
				sendto(fd, q, 8, 0, res->ai_addr, static_cast<int>(res->ai_addrlen));
				freeaddrinfo(res);
				offen.push_back({i, fd, t0, nonce});
			}
			const auto ende = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
			while (!offen.empty() && std::chrono::steady_clock::now() < ende)
			{
				std::vector<pollfd> pf;
				for (auto& o : offen) pf.push_back({static_cast<decltype(pollfd::fd)>(o.fd), POLLIN, 0});
				const int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(ende - std::chrono::steady_clock::now()).count());
#ifdef _WIN32
				if (WSAPoll(pf.data(), static_cast<ULONG>(pf.size()), std::max(ms, 1)) <= 0) break;
#else
				if (poll(pf.data(), pf.size(), std::max(ms, 1)) <= 0) break;
#endif
				for (size_t k = pf.size(); k-- > 0;)
				{
					if (!(pf[k].revents & POLLIN)) continue;
					Offen o = offen[k];
					char b[512];
					const int n = static_cast<int>(recv(o.fd, b, sizeof b, 0));
					if (n >= 15 && std::memcmp(b, "T2IN", 4) == 0 && std::memcmp(b + 4, &o.nonce, 4) == 0)
					{
						Eintrag& e = v[o.i];
						auto u16 = [&](int p) { return static_cast<int>(static_cast<unsigned char>(b[p]) | (static_cast<unsigned char>(b[p + 1]) << 8)); };
						e.proto = u16(8);
						e.spieler = u16(10);
						e.max = u16(12);
						e.pw = b[14] != 0;
						const std::string rest(b + 15, static_cast<size_t>(n - 15));
						e.name = rest.substr(0, rest.find('\0'));
						e.motd = rest.find('\0') != std::string::npos ? rest.substr(rest.find('\0') + 1) : "";
						e.ping = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - o.t0).count());
						e.antwort = true;
					}
#ifdef _WIN32
					closesocket(o.fd);
#else
					close(o.fd);
#endif
					offen.erase(offen.begin() + static_cast<long>(k));
				}
			}
			for (auto& o : offen)
#ifdef _WIN32
				closesocket(o.fd);
#else
				close(o.fd);
#endif
		}

		// Issue #44: gateways in the own network are found without typing an address. One broadcast "T2IN"+nonce to
		// 255.255.255.255 on the default gateway port 27713 (the gateway answers this query like a unicast one); every
		// answer becomes an entry "ip:27713" marked LAN. PS2XGS_LAN_PORT changes the port (tests).
		void lanSuchen(std::vector<Eintrag>& v)
		{
#ifdef _WIN32
			static bool wsa = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
			(void)wsa;
#endif
			const int port = std::atoi(envOr("PS2XGS_LAN_PORT", "27713"));
			const int fd = static_cast<int>(socket(AF_INET, SOCK_DGRAM, 0));
			if (fd < 0) return;
			int ja = 1; setsockopt(fd, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&ja), sizeof ja);
			sockaddr_in ziel{}; ziel.sin_family = AF_INET; ziel.sin_port = htons(static_cast<u16>(port)); ziel.sin_addr.s_addr = htonl(INADDR_BROADCAST);
			if (const char* z = std::getenv("PS2XGS_LAN_ZIEL"); z && *z) inet_pton(AF_INET, z, &ziel.sin_addr);   // tests without a network: e.g. 127.0.0.1
			const uint32_t nonce = 0x4C414E00u ^ static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
			char q[8] = {'T', '2', 'I', 'N'}; std::memcpy(q + 4, &nonce, 4);
			const auto t0 = std::chrono::steady_clock::now();
			// 255.255.255.255 is not delivered back to this PC on Linux (j2775): a gateway started on the player's own PC
			// ("Host your own gateway") is asked at 127.0.0.1, and each network's own broadcast address is asked too
			std::vector<sockaddr_in> ziele{ziel};
			if (!std::getenv("PS2XGS_LAN_ZIEL"))
			{
				sockaddr_in lo = ziel; lo.sin_addr.s_addr = htonl(INADDR_LOOPBACK); ziele.push_back(lo);
#ifndef _WIN32
				ifaddrs* ifs = nullptr;
				if (getifaddrs(&ifs) == 0)
				{
					for (ifaddrs* i = ifs; i; i = i->ifa_next)
						if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr)
						{ sockaddr_in b2 = ziel; b2.sin_addr = reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)->sin_addr; ziele.push_back(b2); }
					freeifaddrs(ifs);
				}
#endif
			}
			int gesendet = 0;
			for (const auto& z : ziele) gesendet += sendto(fd, q, 8, 0, reinterpret_cast<const sockaddr*>(&z), sizeof z) == 8 ? 1 : 0;
			if (std::getenv("PS2XGS_LAN_TEST")) std::fprintf(stderr, "[serverliste] LAN query sent to %d of %zu addresses\n", gesendet, ziele.size());
			const auto ende = t0 + std::chrono::milliseconds(900);
			while (std::chrono::steady_clock::now() < ende)
			{
				pollfd pf{static_cast<decltype(pollfd::fd)>(fd), POLLIN, 0};
				const int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(ende - std::chrono::steady_clock::now()).count());
#ifdef _WIN32
				if (WSAPoll(&pf, 1, std::max(ms, 1)) <= 0) break;
#else
				if (poll(&pf, 1, std::max(ms, 1)) <= 0) break;
#endif
				char b[512]; sockaddr_in von{}; socklen_t vl = sizeof von;
				const int n = static_cast<int>(recvfrom(fd, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&von), &vl));
				if (n < 15 || std::memcmp(b, "T2IN", 4) != 0 || std::memcmp(b + 4, &nonce, 4) != 0) continue;
				char ip[64] = {}; inet_ntop(AF_INET, &von.sin_addr, ip, sizeof ip);
				const std::string adr = std::string(ip) + ":" + std::to_string(ntohs(von.sin_port));
				Eintrag* e = nullptr;
				for (auto& x : v) if (x.adresse == adr) e = &x;
				if (!e) { v.emplace_back(); e = &v.back(); e->adresse = adr; }
				auto u16 = [&](int p) { return static_cast<int>(static_cast<unsigned char>(b[p]) | (static_cast<unsigned char>(b[p + 1]) << 8)); };
				e->proto = u16(8); e->spieler = u16(10); e->max = u16(12); e->pw = b[14] != 0;
				const std::string rest(b + 15, static_cast<size_t>(n - 15));
				e->name = rest.substr(0, rest.find('\0')) + " (LAN)";
				e->motd = rest.find('\0') != std::string::npos ? rest.substr(rest.find('\0') + 1) : "";
				e->ping = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
				e->antwort = true; e->lan = true;
			}
#ifdef _WIN32
			closesocket(fd);
#else
			close(fd);
#endif
			// the own gateway answers on 127.0.0.1 and on its LAN address: keep the LAN address (the one friends use too)
			auto portVon = [](const std::string& a) { return a.substr(a.rfind(':') + 1); };
			std::vector<Eintrag> rest;
			for (size_t i = 0; i < v.size(); ++i)
			{
				const Eintrag& e = v[i]; bool doppelt = false;
				if (e.lan && e.adresse.rfind("127.", 0) == 0)
					for (size_t j = 0; j < v.size(); ++j)
						if (j != i && v[j].lan && v[j].adresse.rfind("127.", 0) != 0 && v[j].name == e.name && portVon(v[j].adresse) == portVon(e.adresse)) doppelt = true;
				if (!doppelt) rest.push_back(e);
			}
			v.swap(rest);
		}

		void aktualisieren(const std::string& favoriten, const std::string& aktuell)
		{
			if (laeuft.exchange(true)) return;
			{ std::lock_guard<std::mutex> lk(om); meldung = "Suche Server ..."; }
			std::thread([favoriten, aktuell] {
				std::vector<std::string> adressen;
				std::string fehler;
				// Community-Liste laden (Zeilen "host[:port]   # Kommentar")
				if (std::string_view(listenUrl()) == "none") {}   // PS2XGS_SERVERLISTE=none: no community list (tests, offline)
				else if (auto dl = HTTPDownloader::Create())
				{
					dl->CreateRequest(listenUrl(), [&](s32 code, const std::string&, HTTPDownloader::Request::Data data) {
						if (code != 200) { fehler = "Server list not reachable (" + std::to_string(code) + ")"; return; }
						std::string text(data.begin(), data.end());
						size_t p = 0;
						while (p < text.size())
						{
							size_t e = text.find('\n', p);
							if (e == std::string::npos) e = text.size();
							std::string z = text.substr(p, e - p);
							p = e + 1;
							if (const size_t h = z.find('#'); h != std::string::npos) z.resize(h);
							for (auto& a : teilen(z, ' ')) { adressen.push_back(a); break; }
						}
					});
					dl->WaitForAllRequests();
				}
				if (std::getenv("PS2XGS_LAN_TEST")) std::fprintf(stderr, "[serverliste] list download done: %zu addresses %s\n", adressen.size(), fehler.c_str());
				std::vector<Eintrag> v;
				auto dazu = [&](const std::string& a, bool fav) {
					for (auto& e : v) if (e.adresse == a) { e.fav = e.fav || fav; return; }
					Eintrag e; e.adresse = a; e.fav = fav; e.name = a; v.push_back(e);
				};
				for (auto& a : teilen(favoriten, ',')) dazu(a, true);
				for (auto& a : adressen) dazu(a, false);
				if (!aktuell.empty()) dazu(aktuell, false);
				abfragen(v);
				if (std::getenv("PS2XGS_LAN_TEST")) std::fprintf(stderr, "[serverliste] unicast queries done, LAN search\n");
				lanSuchen(v);
				int erreichbar = 0;
				for (auto& e : v) erreichbar += e.antwort ? 1 : 0;
				std::lock_guard<std::mutex> lk(om);
				liste = std::move(v);
				auswahl = -1;
				meldung = (fehler.empty() ? "" : fehler + " - ") + std::to_string(erreichbar) + " of " + std::to_string(liste.size()) + " servers reachable";
				if (std::getenv("PS2XGS_LAN_TEST")) for (auto& e : liste) std::fprintf(stderr, "[serverliste] %s | %s | %d/%d | ping %d | lan %d | answer %d\n", e.adresse.c_str(), e.name.c_str(), e.spieler, e.max, e.ping, e.lan ? 1 : 0, e.antwort ? 1 : 0);
				laeuft.store(false);
			}).detach();
		}
	}

	// Test hook PS2XGS_LAN_TEST=1: refresh the server list once 8 s after the bridge is loaded (no window needed) and log it
	static const bool s_lanTestStart = [] {
		if (std::getenv("PS2XGS_LAN_TEST")) { std::fprintf(stderr, "[serverliste] LAN test: refresh in 8 s\n"); std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(8)); std::fprintf(stderr, "[serverliste] refreshing\n"); online::aktualisieren("", ""); }).detach(); }
		return true; }();
	// Tab "Online" in the game menu: player name, server list (sortable/filterable), connect, favourites, direct address
	bool onlineTab(Cfg& c, bool& schliessen)
	{
		using namespace online;
		bool geaendert = false;
		if (nameEingabe[0] == 0 && !c.onlineName.empty()) std::snprintf(nameEingabe, sizeof nameEingabe, "%s", c.onlineName.c_str());
		ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 1.5f); ImGui::TextColored(ImVec4(0.949f, 0.706f, 0.227f, 1.0f), "%s", tr("Play online")); ImGui::PopFont();
		ImGui::TextDisabled("%s", tr("Pick a server and connect. Then confirm \"TS2 Online\" in the game: Start Game hosts, Join Game lists the games on the server."));
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12);
		if (ImGui::InputText(tr("Player name"), nameEingabe, sizeof nameEingabe)) { c.onlineName = nameEingabe; geaendert = true; }
		ImGui::SameLine();
		ImGui::TextDisabled("  Server: %s", c.onlineServer.empty() ? tr("(none)") : c.onlineServer.c_str());
		{
			std::lock_guard<std::mutex> lk(om);
			if (!spielStatus.empty()) ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f), "%s", spielStatus.c_str());
		}
		if (ImGui::Button(laeuft.load() ? tr("Searching ...") : tr("Refresh")) && !laeuft.load()) aktualisieren(c.onlineFavs, c.onlineServer);
		ImGui::SameLine();
		ImGui::Checkbox(tr("not full"), &nurFrei);
		ImGui::SameLine();
		ImGui::Checkbox(tr("no password"), &nurOffen);
		ImGui::SameLine();
		ImGui::Checkbox(tr("favourites only"), &nurFav);
		ImGui::SameLine();
		{ std::lock_guard<std::mutex> lk(om); ImGui::TextDisabled("%s", meldung.c_str()); }

		std::string verbinden;
		bool verbindenPw = false;
		const float tabH = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 3.2f;
		if (ImGui::BeginTable("##server", 6, ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
				ImVec2(0, std::max(tabH, ImGui::GetFontSize() * 6))))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("*", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, ImGui::GetFontSize() * 1.4f);
			ImGui::TableSetupColumn(tr("Server"), ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn(tr("Players"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, ImGui::GetFontSize() * 4.5f);
			ImGui::TableSetupColumn(tr("Ping"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort, ImGui::GetFontSize() * 4.0f);
			ImGui::TableSetupColumn(tr("PW"), ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 2.2f);
			ImGui::TableSetupColumn(tr("Message"), ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableHeadersRow();
			std::lock_guard<std::mutex> lk(om);
			if (ImGuiTableSortSpecs* sp = ImGui::TableGetSortSpecs(); sp && sp->SpecsDirty && sp->SpecsCount > 0)
			{
				const int col = sp->Specs[0].ColumnIndex;
				const bool ab = sp->Specs[0].SortDirection == ImGuiSortDirection_Descending;
				std::stable_sort(liste.begin(), liste.end(), [&](const Eintrag& a, const Eintrag& b) {
					if (a.antwort != b.antwort) return a.antwort; // erreichbare zuerst
					int x = 0;
					if (col == 1) x = a.name.compare(b.name);
					else if (col == 2) x = a.spieler - b.spieler;
					else if (col == 3) x = a.ping - b.ping;
					else if (col == 4) x = int(a.pw) - int(b.pw);
					else if (col == 5) x = a.motd.compare(b.motd);
					return ab ? x > 0 : x < 0;
				});
				sp->SpecsDirty = false;
				auswahl = -1;
			}
			for (int i = 0; i < static_cast<int>(liste.size()); ++i)
			{
				Eintrag& e = liste[static_cast<size_t>(i)];
				if (nurFrei && e.antwort && e.spieler >= e.max) continue;
				if (nurOffen && e.pw) continue;
				if (nurFav && !e.fav) continue;
				ImGui::TableNextRow();
				ImGui::PushID(i);
				ImGui::TableNextColumn();
				if (ImGui::SmallButton(e.fav ? "*##f" : ".##f"))
				{
					e.fav = !e.fav;
					std::string f;
					for (auto& x : liste) if (x.fav) f += (f.empty() ? "" : ",") + x.adresse;
					c.onlineFavs = f;
					geaendert = true;
				}
				ImGui::TableNextColumn();
				const bool aktuell = e.adresse == c.onlineServer;
				if (ImGui::Selectable((e.antwort ? e.name : e.adresse + tr(" (no answer)")).c_str(), auswahl == i || aktuell,
						ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap))
				{
					auswahl = i;
					if (ImGui::IsMouseDoubleClicked(0) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyPressed(ImGuiKey_Enter))
					{ verbinden = e.adresse; verbindenPw = e.pw; }
				}
				if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s%s", e.adresse.c_str(), e.proto && e.proto != 1 ? tr("  (other version)") : "");
				ImGui::TableNextColumn();
				if (e.antwort) ImGui::Text("%d/%d", e.spieler, e.max); else ImGui::TextDisabled("-");
				ImGui::TableNextColumn();
				if (e.antwort) ImGui::TextColored(e.ping < 60 ? ImVec4(0.5f, 0.9f, 0.5f, 1) : e.ping < 120 ? ImVec4(0.95f, 0.85f, 0.4f, 1) : ImVec4(0.95f, 0.5f, 0.4f, 1), "%d ms", e.ping);
				else ImGui::TextDisabled("-");
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(e.pw ? tr("yes") : "");
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(e.motd.c_str());
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		{
			std::lock_guard<std::mutex> lk(om);
			const bool sel = auswahl >= 0 && auswahl < static_cast<int>(liste.size());
			if (!sel) ImGui::BeginDisabled();
			if (ImGui::Button(tr("  Connect  ")) && sel) { verbinden = liste[static_cast<size_t>(auswahl)].adresse; verbindenPw = liste[static_cast<size_t>(auswahl)].pw; }
			if (!sel) ImGui::EndDisabled();
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
		ImGui::InputTextWithHint("##adr", tr("address (host:port)"), eingabe, sizeof eingabe);
		ImGui::SameLine();
		if (ImGui::Button(tr("Connect to address")) && eingabe[0]) verbinden = eingabe;
		ImGui::SameLine();
		if (ImGui::Button(tr("Add favourite")) && eingabe[0])
		{
			c.onlineFavs += (c.onlineFavs.empty() ? "" : ",") + std::string(eingabe);
			geaendert = true;
			aktualisieren(c.onlineFavs, c.onlineServer);
		}
		ImGui::TextDisabled("%s", tr("Host your own: ts2-server (see server/ in the project). Permanent listing: server/servers.txt."));

		if (!verbinden.empty())
		{
			if (verbindenPw) { pwFuer = verbinden; pwEingabe[0] = 0; ImGui::OpenPopup("##pwpopup"); }
			else
			{
				c.onlineServer = verbinden;
				c.onlinePw.clear();
				geaendert = true;
				std::lock_guard<std::mutex> lk(om);
				spielStatus = tr("Selected: ") + verbinden + tr(" - now confirm \"TS2 Online\" in the game");
				if (vonSpielGeoeffnet) schliessen = true;
			}
		}
		if (ImGui::BeginPopupModal("##pwpopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
		{
			ImGui::Text(tr("Password for %s"), pwFuer.c_str());
			if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
			const bool enter = ImGui::InputText("##pw", pwEingabe, sizeof pwEingabe, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
			if (ImGui::Button("OK") || enter)
			{
				c.onlineServer = pwFuer;
				c.onlinePw = pwEingabe;
				geaendert = true;
				{ std::lock_guard<std::mutex> lk(om); spielStatus = tr("Selected: ") + pwFuer + tr(" - now confirm \"TS2 Online\" in the game"); }
				if (vonSpielGeoeffnet) schliessen = true;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button(tr("Cancel"))) ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		return geaendert;
	}

	void draw()
	{
		ps2xext::draw(ImGui::GetBackgroundDrawList());
		{ bool an; { std::lock_guard<std::mutex> lk(m); an = cfg.showFps; } ps2xfps::zeichnen(an); }
		static bool styled = false;
		if (opOeffnen.exchange(false) && active.load())
		{
			s_hubModus = true;
			open.store(true);
		}
		if (!open.load()) s_hubModus = false;
		if (online::oeffnen.exchange(false) && online::aktiv() && active.load())
		{
			online::vonSpielGeoeffnet = true;
			s_onlineTabWaehlen = true;
			open.store(true);
			Cfg c0; { std::lock_guard<std::mutex> lk(m); c0 = cfg; }
			online::aktualisieren(c0.onlineFavs, c0.onlineServer);
		}
		if (!open.load()) online::vonSpielGeoeffnet = false;
		{
			// test runs only (PS2XGS_CFG_WATCH=1, switch matrix kb/51): the settings file is read again when it changes and applied
			// like a change in the menu, so one run can step through every switch, resolution and picture setting
			static const bool s_watch = [] { const char* e = std::getenv("PS2XGS_CFG_WATCH"); return e && *e == '1'; }();
			if (s_watch)
			{
				static double s_naechste = 0.0, s_shotAt = 0.0; static long long s_mtime = -1; static std::string s_shotName;
				if (ImGui::GetTime() >= s_naechste)
				{
					s_naechste = ImGui::GetTime() + 0.25;
					struct stat sb {};
					if (stat(iniPath().c_str(), &sb) == 0)
					{
						const long long mt = static_cast<long long>(sb.st_mtime) * 1000000000LL + static_cast<long long>(sb.st_size);
						if (s_mtime >= 0 && mt != s_mtime)
						{
							load(0.0f); applyAt.store(ImGui::GetTime());
							// "#matrix=<name>" in the file: a picture of the output (same path as F12) 2 s after the change
							std::ifstream f(iniPath()); std::string z; s_shotName.clear();
							while (std::getline(f, z)) if (z.rfind("#matrix=", 0) == 0) { s_shotName = z.substr(8); while (!s_shotName.empty() && (s_shotName.back() == '\r' || s_shotName.back() == ' ')) s_shotName.pop_back(); }
							s_shotAt = s_shotName.empty() ? 0.0 : ImGui::GetTime() + 2.0;
							Console.WriteLn("[ps2xmenu] settings file changed: applied (test) %s", s_shotName.c_str());
						}
						s_mtime = mt;
					}
				}
				if (s_shotAt > 0.0 && ImGui::GetTime() >= s_shotAt)
				{
					s_shotAt = 0.0; const std::string p = ps2xhot::shotDir() + "/" + s_shotName + ".png";
					gsCall([p]() { ps2xShotAspect(); GSQueueSnapshot(p); });
					Console.WriteLn("[ps2xmenu] matrix shot %s", p.c_str());
				}
			}
		}
#if defined(__ANDROID__)
		ps2xtouch::zeichnen();
#endif
		if (const double at = applyAt.load(); at > 0.0 && (ImGui::GetTime() >= at || !open.load()))
		{
			applyAt.store(0.0);
			applyPending.store(true);
		}
		if (!open.load())
		{
			// the game's lobby screen is up (Online+ -> Co-op Lobby): its content, drawn into the game picture; the game
			// keeps running, its own screen handles triangle = back
			if (koop::bildschirm.load() && active.load()) { feedInput(); if (!styled) { style(); styled = true; } koop::ts2LobbyZeichnen(); }
			else s_prevNav = 0;
			// The first seconds: a subtle hint how to open the menu
			static const auto s_t0 = std::chrono::steady_clock::now();
			const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - s_t0).count();
			{
				// Low stimulus "soft cuts": after a hard camera cut the picture fades in from dark over 250 ms instead of
				// changing its whole brightness in one frame (option weiche_schnitte, the game reports cuts via option 42)
				int ws; { std::lock_guard<std::mutex> lk(m); ws = cfg.weichSchnitt; }
				const long long dt = ps2xosd::jetztMs() - ps2xosd::schnittMs.load();
				if (ws && !open.load() && dt >= 0 && dt < 250)
				{
					const int a = static_cast<int>(200.0f * (1.0f - static_cast<float>(dt) / 250.0f));
					ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, a));
				}
			}
			{
				// 20 Dec 2026 (user: players must be told after installing that the renderer was rebuilt natively, the old one is gone
				// and errors can happen): one-time notice on the first start of 1.6. Marker file in the config folder, shown once,
				// closed with Enter / A or after 40 s. Never in scripted or hidden test runs.
				static int hinweis = -1; static std::chrono::steady_clock::time_point hinweisAb;
				static const std::string hinweisDatei = dir() + "/notice_renderer_1.6.txt";
				if (hinweis < 0)
				{
					const bool test = std::getenv("SOTC_INPUT") || std::getenv("PS2X_HIDE_WINDOW") || std::getenv("PS2XGS_NO_NOTICE") || std::getenv("TS2_LOBBY_TEST");
					std::ifstream f(hinweisDatei);
					hinweis = (!test && !f.good() && std::strcmp(cfgName(), "ts2-recomp") == 0) ? 1 : 0;
					hinweisAb = std::chrono::steady_clock::now();
				}
				if (hinweis == 1)
				{
					const double sek = std::chrono::duration<double>(std::chrono::steady_clock::now() - hinweisAb).count();
					// 20 Dec (user on the Steam Deck: the notice could not be closed): ImGui never sees the gamepad here, so the pad
					// state the game gets counts too: Cross / A, Circle, Start or any mouse click close it; after 20 s it goes by itself.
					bool zu = sek > 15.0;   // 22 Dec 2026 (user: must go away on every platform, or after 15 s)
					static u32 padVor = 0xFFFFu;
					const u32 pad = ps2xosd::btns.load();
					const bool padNeu = (pad & ~padVor & 0xFFFFu) != 0;   // 22 Dec 2026: any pad button
					bool tasteNeu = false; for (int kk = ImGuiKey_NamedKey_BEGIN; kk < ImGuiKey_NamedKey_END && !tasteNeu; ++kk) { if (kk >= ImGuiKey_MouseLeft && kk <= ImGuiKey_MouseWheelY) continue; tasteNeu = ImGui::IsKeyPressed(static_cast<ImGuiKey>(kk), false); }   // any key
					padVor = pad;
					if (sek > 1.5 && (padNeu || tasteNeu || ImGui::IsMouseClicked(1) || ImGui::IsMouseClicked(2) || ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))) zu = true;
					const ImGuiViewport* vp = ImGui::GetMainViewport();
					const float fs = ImGui::GetFontSize();
					ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
					ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.9f, fs * 34.f), 0.f), ImGuiCond_Always);
					ImGui::SetNextWindowBgAlpha(0.94f);
					if (ImGui::Begin("##hinweis16", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize))
					{
						ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 205, 60, 255));
						ImGui::TextWrapped("CRYSTAL CUT 1.6: A BRAND NEW RENDERER");
						ImGui::PopStyleColor();
						ImGui::Separator();
						ImGui::TextWrapped("Every picture you see is now drawn by our own renderer, rebuilt from scratch and running natively on your graphics card. The old emulator graphics are gone for good.");
						ImGui::Spacing();
						ImGui::TextWrapped("It is faster, sharper and goes up to 6x resolution. It is also brand new, so you may run into graphics glitches we have not seen yet.");
						ImGui::Spacing();
						ImGui::TextWrapped("Something looks wrong? Send your play.log (app/build/play.log) on our Discord in #send-logs or open a GitHub issue. Every report helps.");
						ImGui::Spacing();
						ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(170, 180, 200, 255));
						ImGui::TextWrapped("Press any key or button, or click, to continue (closes by itself after 15 seconds). Shown once.");
						ImGui::PopStyleColor();
						if (ImGui::Button("Got it")) zu = true;
					}
					ImGui::End();
					if (zu) { hinweis = 0; std::ofstream o(hinweisDatei); o << "shown\n"; }
				}
			}
			{
				// 20 Dec 2026 (user: "people must see what happens"): while the renderer prepares its shaders a bar at the bottom
				// shows it ("Preparing graphics shaders 12 / 62"), 3 s "ready" afterwards; a notice line when new ones wait for the next start
				const int g = ps2xshader::gesamt.load(), d = ps2xshader::fertig.load();
				const long long now = ps2xosd::jetztMs(), zu = ps2xshader::zuletzt.load();
				const bool laeuft = g > 0 && d < g, eben = g > 0 && d >= g && now - zu < 3000;
				std::string hw; long long hab = 0; { std::lock_guard<std::mutex> lk(ps2xshader::m); hw = ps2xshader::hinweis; hab = ps2xshader::hinweisAb; }
				const bool zeigHinweis = !hw.empty() && now - hab < 8000;
				if (laeuft || eben || zeigHinweis)
				{
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					const ImGuiViewport* vp = ImGui::GetMainViewport();
					const float fs = ImGui::GetFontSize(), bw = std::min(vp->WorkSize.x * 0.42f, fs * 22.f), bh = fs * 0.45f;
					const ImVec2 p0(vp->WorkPos.x + fs * 1.2f, vp->WorkPos.y + vp->WorkSize.y - fs * 3.4f);
					std::string txt = laeuft ? fmt::format("Preparing graphics shaders {} / {}", d, g) : eben ? std::string("Graphics shaders ready") : hw;
					const ImVec2 ts = ImGui::CalcTextSize(txt.c_str());
					const float w = std::max(bw, ts.x);
					dl->AddRectFilled(ImVec2(p0.x - fs * 0.6f, p0.y - fs * 0.5f), ImVec2(p0.x + w + fs * 0.6f, p0.y + ts.y + bh + fs * 0.9f), IM_COL32(10, 16, 32, 200), fs * 0.3f);
					dl->AddText(p0, laeuft ? IM_COL32(255, 205, 60, 255) : IM_COL32(200, 215, 235, 255), txt.c_str());
					if (laeuft || eben)
					{
						const ImVec2 b0(p0.x, p0.y + ts.y + fs * 0.35f);
						const float f = g > 0 ? std::clamp(static_cast<float>(d) / static_cast<float>(g), 0.f, 1.f) : 1.f;
						dl->AddRectFilled(b0, ImVec2(b0.x + w, b0.y + bh), IM_COL32(40, 50, 75, 255), bh * 0.5f);
						dl->AddRectFilled(b0, ImVec2(b0.x + w * f, b0.y + bh), IM_COL32(255, 205, 60, 255), bh * 0.5f);
					}
				}
			}
			{
				// Input display (debug option, default off): what the game currently gets from the pad/keyboard
				bool show; { std::lock_guard<std::mutex> lk(m); show = cfg.showInput; }
				if (show)
				{
					const u32 b = ps2xosd::btns.load(), ax = ps2xosd::axes.load(), kb = ps2xosd::keyBtns.load();
					static const char* kN[16] = {"SEL", "L3", "R3", "START", "UP", "RIGHT", "DOWN", "LEFT", "L2", "R2", "L1", "R1", "TRI", "O", "X", "SQ"};
					std::string txt = fmt::format("L {:3d},{:3d}  R {:3d},{:3d} ", (ax & 0xFF), ((ax >> 8) & 0xFF), ((ax >> 16) & 0xFF), (ax >> 24));
					for (int i = 0; i < 16; ++i) if (b & (1u << i)) { txt += kN[i]; txt += (kb & (1u << i)) ? "(Tast) " : " "; }
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					const float fs = ImGui::GetFontSize();
					const ImVec2 p0(fs * 1.2f, fs * 1.0f);
					const ImVec2 ts = ImGui::CalcTextSize(txt.c_str());
					dl->AddRectFilled(ImVec2(p0.x - fs * 0.4f, p0.y - fs * 0.3f), ImVec2(p0.x + ts.x + fs * 0.4f, p0.y + ts.y + fs * 0.3f), IM_COL32(0, 0, 0, 150), fs * 0.2f);
					dl->AddText(p0, IM_COL32(120, 255, 140, 255), txt.c_str());
				}
			}
			{
				// MapMaker key help (option mapmaker_tastenhilfe, default on): the MapMaker shows PS2 button symbols; while the
				// player uses keyboard/mouse (last 20 s) a small legend at the right edge names the keys bound to those buttons
				int mh; ps2xmenu::Cfg kopie; { std::lock_guard<std::mutex> lk(m); mh = cfg.mmHilfe; if (mh) kopie = cfg; }
				const long long tm = ps2xosd::tastMs.load();
				static const bool mhTest = std::getenv("PS2XGS_MMHILFE_TEST") != nullptr;   // tests: as if the keyboard had just been used
				if (mh && ps2xosd::mapmaker.load() && !open.load() && (mhTest || (tm && ps2xosd::jetztMs() - tm < 20000)))
				{
					struct Z { const char* sym; unsigned wert; };
					static const Z kZ[] = {{"X (Cross)", 0x4000}, {"Triangle", 0x1000}, {"Circle", 0x2000}, {"Square", 0x8000}, {"L1", 0x0400}, {"R1", 0x0800},
						{"L2", 0x0100}, {"R2", 0x0200}, {"D-pad up", 0x0010}, {"D-pad down", 0x0040}, {"D-pad left", 0x0080}, {"D-pad right", 0x0020},
						{"Start", 0x0008}, {"Select", 0x0001}};
					std::string txt = tr("MapMaker keys");
					for (const Z& z : kZ)
					{
						std::string k;
						for (int i = 0; i < kAnzAktionen; ++i)
							if (kAktionen[i].wirkung == W_TASTE && kAktionen[i].wert == z.wert)
								for (int j = 0; j < 2; ++j) if (kopie.bel[i][j]) { if (!k.empty()) k += " / "; k += tastenName(kopie.bel[i][j]); }
						if (!k.empty()) { txt += "\n"; txt += tr(z.sym); txt += "  =  "; txt += k; }
					}
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					const float fs = ImGui::GetFontSize();
					const ImVec2 ts = ImGui::CalcTextSize(txt.c_str());
					const ImVec2 ds = ImGui::GetIO().DisplaySize;
					const ImVec2 p0(ds.x - ts.x - fs * 1.2f, fs * 1.0f);
					dl->AddRectFilled(ImVec2(p0.x - fs * 0.5f, p0.y - fs * 0.4f), ImVec2(p0.x + ts.x + fs * 0.5f, p0.y + ts.y + fs * 0.4f), IM_COL32(0, 0, 0, 170), fs * 0.3f);
					dl->AddText(p0, IM_COL32(235, 235, 235, 255), txt.c_str());
				}
			}
			{
				// Own crosshair at the screen centre while playing with the mouse (the game's aim HUD is hidden, aim mode is held for exact shots)
				int art, immer; { std::lock_guard<std::mutex> lk(m); art = cfg.fadenkreuz; immer = cfg.fadenkreuzImmer; }
				// #54: with "crosshair always" also in hip fire with classic controls (the game reports that state as message 61)
				const bool zeigen = ps2xosd::ego.load() || (immer != 0 && ps2xosd::egoKlassisch.load());
				{ static const bool xlog = std::getenv("PS2XGS_XLOG") != nullptr; static int altZ = -1;   // test log: crosshair drawn or not
				  const int z = (zeigen && !ps2xosd::zoomAktiv.load() && !open.load() && art != 3) ? 1 : 0;
				  if (xlog && z != altZ) { altZ = z; Console.WriteLn("[ps2xmenu] crosshair %s (mouse %d, classic %d, always %d)", z ? "drawn" : "hidden", ps2xosd::ego.load() ? 1 : 0, ps2xosd::egoKlassisch.load() ? 1 : 0, immer); } }
				if (zeigen && !ps2xosd::zoomAktiv.load() && !open.load() && art != 3)
				{
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					ps2xImSpiel spiel(dl); const ImVec2 ds = spiel.ds;
					const float cx = std::floor(spiel.mitte.x), cy = std::floor(spiel.mitte.y);
					const float u = std::max(1.0f, std::round(ds.y / 540.0f)); // Strichstaerke
					const float in = 4.0f * u, out = 11.0f * u;
					const ImU32 sch = IM_COL32(0, 0, 0, 170), hell = IM_COL32(255, 255, 255, 235);
					const ImVec2 a[4][2] = {{{cx - out, cy}, {cx - in, cy}}, {{cx + in, cy}, {cx + out, cy}}, {{cx, cy - out}, {cx, cy - in}}, {{cx, cy + in}, {cx, cy + out}}};
					if (art == 0)
					{
						for (const auto& l : a) dl->AddLine(l[0], l[1], sch, u * 3.0f);
						for (const auto& l : a) dl->AddLine(l[0], l[1], hell, u);
					}
					else if (art == 2)
					{
						dl->AddCircle(ImVec2(cx, cy), out, sch, 48, u * 3.0f);
						dl->AddCircle(ImVec2(cx, cy), out, hell, 48, u);
					}
					dl->AddCircleFilled(ImVec2(cx, cy), u * (art == 1 ? 2.6f : 1.6f), sch); dl->AddCircleFilled(ImVec2(cx, cy), u * (art == 1 ? 1.7f : 0.9f), hell);
				}
			}
			{
				// Online+ hit marker (white X, 0.32 s) and kill marker (red X, larger, 0.6 s) around the screen centre.
				// Made bigger, thicker and longer in 1.1.1 (user report: the hit feedback was too weak to notice).
				bool imp, mk; { std::lock_guard<std::mutex> lk(m); imp = cfg.impact != 0; mk = cfg.impactMarker != 0; }
				static const bool impEnv = [] { const char* e = std::getenv("TS2_IMPACT"); return e && *e == '1'; }();
				if (impEnv) { imp = true; mk = true; }
				if (!onlinePlus()) imp = false;
				if (imp && mk && !open.load())
				{
					const long long jetzt = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
					const float aT = static_cast<float>(jetzt - ps2xosd::trefferMs.load()) / 1000.0f, aK = static_cast<float>(jetzt - ps2xosd::killMs.load()) / 1000.0f;
					const bool kill = aK >= 0.0f && aK < 0.6f, treffer = aT >= 0.0f && aT < 0.32f;
					if (kill || treffer)
					{
						ImDrawList* dl = ImGui::GetForegroundDrawList();
						ps2xImSpiel spiel(dl); const ImVec2 ds = spiel.ds;
						const float cx = std::floor(spiel.mitte.x), cy = std::floor(spiel.mitte.y);
						const float u = std::max(1.0f, std::round(ds.y / 540.0f));
						const float t01 = kill ? aK / 0.6f : aT / 0.32f;
						const float in = (kill ? 11.0f : 8.0f) * u + t01 * 4.0f * u, out = in + (kill ? 15.0f : 11.0f) * u;
						const int al = static_cast<int>(255 * (1.0f - t01 * t01));
						const ImU32 sch = IM_COL32(0, 0, 0, al * 2 / 3), col = kill ? IM_COL32(255, 60, 50, al) : IM_COL32(255, 255, 255, al);
						const float d = 0.7071f;
						for (int q = 0; q < 4; ++q)
						{
							const float sx = (q & 1) ? 1.0f : -1.0f, sy = (q & 2) ? 1.0f : -1.0f;
							const ImVec2 a(cx + sx * in * d, cy + sy * in * d), b(cx + sx * out * d, cy + sy * out * d);
							dl->AddLine(a, b, sch, u * (kill ? 5.5f : 4.5f));
							dl->AddLine(a, b, col, u * (kill ? 3.2f : 2.4f));
						}
						if (kill)
						{
							const char* txt = "+100 XP";
							ImFont* xf = ps2xschrift::fett(); if (!xf) xf = ImGui::GetFont();
							const float xs = ImGui::GetFontSize() * 1.35f;
							const ImVec2 ts = xf->CalcTextSizeA(xs, FLT_MAX, 0.0f, txt);
							const ImVec2 p0(cx - ts.x * 0.5f, cy + out + 6.0f * u - t01 * 8.0f * u);
							dl->AddText(xf, xs, ImVec2(p0.x + u * 1.5f, p0.y + u * 1.5f), IM_COL32(0, 0, 0, al), txt);
							dl->AddText(xf, xs, p0, IM_COL32(255, 210, 90, al), txt);
						}
					}
				}
			}
			{
				// Online+ arcade layer: red edge flash when hit, big announcer text for multi-kills and streaks
				bool imp, rd, an; { std::lock_guard<std::mutex> lk(m); imp = cfg.impact != 0; rd = cfg.impactRand != 0; an = cfg.impactAnsage != 0; }
				static const bool impEnv2 = [] { const char* e = std::getenv("TS2_IMPACT"); return e && *e == '1'; }();
				if (impEnv2) { imp = true; rd = true; an = true; }
				if (!onlinePlus()) imp = false;
				if (imp && !open.load())
				{
					const long long jetzt = ps2xosd::jetztMs();
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					ps2xImSpiel spiel(dl); const ImVec2 ds = spiel.ds;
					const float aS = static_cast<float>(jetzt - ps2xosd::schadenMs.load()) / 1000.0f;
					if (rd && aS >= 0.0f && aS < 0.6f)
					{
						const float k = (1.0f - aS / 0.6f); const float st = 0.35f + 0.65f * ps2xosd::schadenStaerke.load() / 100.0f;
						const int al = static_cast<int>(200 * k * k * st);
						const ImU32 v = IM_COL32(200, 10, 0, al), z = IM_COL32(200, 10, 0, 0);
						const float bx = ds.x * 0.16f, by = ds.y * 0.18f;
						dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(bx, ds.y), v, z, z, v);
						dl->AddRectFilledMultiColor(ImVec2(ds.x - bx, 0), ImVec2(ds.x, ds.y), z, v, v, z);
						dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(ds.x, by), v, v, z, z);
						dl->AddRectFilledMultiColor(ImVec2(0, ds.y - by), ImVec2(ds.x, ds.y), z, z, v, v);
					}
					std::string txt; long long ams; int stufe;
					{ std::lock_guard<std::mutex> lk(ps2xosd::am); txt = ps2xosd::ansText; ams = ps2xosd::ansMs; stufe = ps2xosd::ansStufe; }
					const float aA = static_cast<float>(jetzt - ams) / 1000.0f;
					if (false && an && !txt.empty() && aA >= 0.0f && aA < 1.8f)   // now shown in-game by the game's own message system
					{
						// pop in (overshoot), hold, fade out
						const float pop = aA < 0.12f ? 0.6f + 0.6f * (aA / 0.12f) : aA < 0.25f ? 1.2f - 0.2f * ((aA - 0.12f) / 0.13f) : 1.0f;
						const float al = aA > 1.3f ? 1.0f - (aA - 1.3f) / 0.5f : 1.0f;
						const float fs = ImGui::GetFontSize() * (2.4f + 0.25f * std::min(stufe, 4)) * pop;
						ImFont* f = ps2xschrift::kopf(); if (!f) f = ImGui::GetFont();
						const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, txt.c_str());
						const ImVec2 p0(std::floor(ds.x * 0.5f - ts.x * 0.5f), std::floor(ds.y * 0.27f - ts.y * 0.5f));
						const ImU32 farbe = stufe >= 4 ? IM_COL32(255, 70, 40, static_cast<int>(255 * al)) : stufe >= 2 ? IM_COL32(255, 150, 30, static_cast<int>(255 * al)) : IM_COL32(255, 220, 80, static_cast<int>(255 * al));
						const float o = std::max(2.0f, fs * 0.06f);
						for (int q = 0; q < 4; ++q) dl->AddText(f, fs, ImVec2(p0.x + ((q & 1) ? o : -o), p0.y + ((q & 2) ? o : -o)), IM_COL32(0, 0, 0, static_cast<int>(200 * al)), txt.c_str());
						dl->AddText(f, fs, p0, farbe, txt.c_str());
					}
				}
			}
			{
				// ---- achievement popup (top centre of the game picture), styled like the game's own frontend boxes: dark
				// panel with the blue glowing edge, menu font. Fades in, holds, fades out; queued unlocks follow ----
				const long long jetzt = ps2xosd::jetztMs();
				ps2xerfolg::E e; float alter = -1.0f; bool klingen = false;
				{
					std::lock_guard<std::mutex> lk(ps2xerfolg::m);
					if (ps2xerfolg::da && jetzt - ps2xerfolg::seit > 5500) ps2xerfolg::da = false;
					if (!ps2xerfolg::da && !ps2xerfolg::warte.empty()) { ps2xerfolg::aktuell = ps2xerfolg::warte.front(); ps2xerfolg::warte.pop_front(); ps2xerfolg::seit = jetzt; ps2xerfolg::da = true; ps2xerfolg::klang = true; std::fprintf(stderr, "[ps2xgs] achievement popup shown: %s (wall %.3f)\n", ps2xerfolg::aktuell.titel.c_str(), std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count()); }
					if (ps2xerfolg::da) { e = ps2xerfolg::aktuell; alter = static_cast<float>(jetzt - ps2xerfolg::seit) / 1000.0f; klingen = ps2xerfolg::klang; ps2xerfolg::klang = false; }
				}
				if (klingen) { int art, vol; { std::lock_guard<std::mutex> lk(m); art = cfg.erfolgKlang; vol = cfg.volume; } ps2xklang::erfolg(art, vol); }
				if (alter >= 0.0f)
				{
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					ps2xImSpiel spiel(dl); const ImVec2 ds = spiel.ds;
					const float al = std::min(1.0f, alter / 0.25f) * (alter > 5.0f ? std::max(0.0f, (5.5f - alter) / 0.5f) : 1.0f);
					const auto A = [&](int r, int g, int b2, int a2) { return IM_COL32(r, g, b2, static_cast<int>(a2 * al)); };
					ImFont* kf = ps2xschrift::kopf(); if (!kf) kf = ImGui::GetFont();
					ImFont* xf = ps2xschrift::text(); if (!xf) xf = ImGui::GetFont();
					const float fs = std::max(14.0f, ds.y * 0.026f), klein = fs * 0.72f, pad = fs * 0.6f;
					const float icon = fs * 2.2f;
					const std::string kopfz = std::string(ps2xmenu::sprache.load() == 1 ? "ERFOLG" : "ACHIEVEMENT");
					const std::string rechts = (e.gesamt > 0 ? std::to_string(e.frei) + "/" + std::to_string(e.gesamt) + "   " : std::string()) + std::to_string(e.punkte) + (e.punkte == 1 ? " pt" : " pts");
					const ImVec2 st = kf->CalcTextSizeA(fs, FLT_MAX, 0, e.titel.c_str()), sx = xf->CalcTextSizeA(fs * 0.85f, FLT_MAX, 0, e.text.c_str());
					const ImVec2 sk = kf->CalcTextSizeA(klein, FLT_MAX, 0, kopfz.c_str()), sr = xf->CalcTextSizeA(klein * 1.1f, FLT_MAX, 0, rechts.c_str());
					const float inhalt = std::max({st.x, sx.x, sk.x + sr.x + pad * 2.0f});
					const float w = std::min(icon + inhalt + pad * 3.2f, ds.x * 0.9f);
					const float h = klein + fs * 0.25f + fs * 1.3f + fs * 0.85f + pad * 1.6f;
					const float x = std::floor(ds.x * 0.5f - w * 0.5f), y = std::floor(ds.y * 0.04f - (1.0f - std::min(1.0f, alter / 0.25f)) * fs * 0.6f);
					const float r = fs * 0.5f;
					// panel and the glowing edge of the game's menu boxes
					dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), A(14, 10, 34, 225), r);
					dl->AddRect(ImVec2(x - 3, y - 3), ImVec2(x + w + 3, y + h + 3), A(70, 120, 255, 55), r + 3, 6.0f);
					dl->AddRect(ImVec2(x - 1, y - 1), ImVec2(x + w + 1, y + h + 1), A(95, 150, 255, 120), r + 1, 3.0f);
					dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), A(185, 215, 255, 235), r, 1.5f);
					// medal: gold disc with a ribbon, like the medal icons in the challenge menus
					const ImVec2 c(x + pad + icon * 0.5f, y + h * 0.56f); const float mr = icon * 0.36f;
					dl->AddTriangleFilled(ImVec2(c.x - mr * 0.9f, c.y - mr * 1.75f), ImVec2(c.x - mr * 0.1f, c.y - mr * 1.75f), ImVec2(c.x - mr * 0.05f, c.y - mr * 0.6f), A(60, 110, 230, 255));
					dl->AddTriangleFilled(ImVec2(c.x + mr * 0.9f, c.y - mr * 1.75f), ImVec2(c.x + mr * 0.1f, c.y - mr * 1.75f), ImVec2(c.x + mr * 0.05f, c.y - mr * 0.6f), A(200, 40, 50, 255));
					dl->AddCircleFilled(c, mr, A(214, 160, 30, 255), 32);
					dl->AddCircleFilled(c, mr * 0.78f, A(250, 205, 70, 255), 32);
					dl->AddCircle(c, mr * 0.78f, A(170, 110, 10, 255), 32, std::max(1.0f, fs * 0.05f));
					dl->AddCircleFilled(ImVec2(c.x - mr * 0.25f, c.y - mr * 0.28f), mr * 0.18f, A(255, 245, 200, 200), 12);
					// texts: small blue label (as the game's screen titles), title in the menu font, description
					const float tx = x + pad * 2.0f + icon; float ty = y + pad * 0.75f;
					dl->AddText(kf, klein, ImVec2(tx, ty), A(110, 165, 255, 255), kopfz.c_str());
					dl->AddText(xf, klein * 1.1f, ImVec2(x + w - pad - sr.x, ty - klein * 0.05f), A(150, 160, 200, 255), rechts.c_str());
					ty += klein + fs * 0.25f;
					dl->AddText(kf, fs, ImVec2(tx + 1, ty + 1), A(0, 0, 0, 180), e.titel.c_str());
					dl->AddText(kf, fs, ImVec2(tx, ty), A(245, 245, 255, 255), e.titel.c_str());
					ty += fs * 1.3f;
					dl->AddText(xf, fs * 0.85f, ImVec2(tx, ty), A(190, 195, 225, 255), e.text.c_str());
					{ static int n = 0; if (std::getenv("PS2XGS_ERFOLG_LOG") && (n++ % 30) == 0) std::fprintf(stderr, "[ps2xgs] achievement popup draw t=%.2f x=%.0f y=%.0f w=%.0f h=%.0f\n", alter, x, y, w, h); }
				}
			}
			if (onlinePlus() && !open.load())
			{
				// ---- Online+ killfeed (top right, under the game's radar) and scoreboard (hold Select / Tab) ----
				ImDrawList* dl = ImGui::GetForegroundDrawList();
				ps2xImSpiel spiel(dl); const ImVec2 ds = spiel.ds;
				const long long jetzt = ps2xosd::jetztMs();
				std::vector<ps2xfeed::Zeile> zl; std::string tafel, tafelInfo;
				{ std::lock_guard<std::mutex> lk(ps2xfeed::m); zl = ps2xfeed::zeilen; tafel = ps2xfeed::tafel; tafelInfo = ps2xfeed::info; }
				ImFont* tf = ps2xschrift::fett(); if (!tf) tf = ImGui::GetFont();
				const float fs = std::max(14.0f, ds.y * 0.028f), pad = fs * 0.35f;
				float y = ds.y * 0.205f;
				zl.clear();   // the killfeed runs in-game now (game's own message lines), not as an overlay
				for (const auto& z : zl)
				{
					const float alter = static_cast<float>(jetzt - z.ms) / 1000.0f;
					if (alter < 0.0f || alter > 6.0f) continue;
					const float al = alter > 5.0f ? 6.0f - alter : 1.0f, ein = std::min(1.0f, alter / 0.15f);
					const std::string k = z.killer.empty() ? std::string() : z.killer, o = z.opfer == "?" ? std::string() : z.opfer;
					const char* mitte = (z.fl & 4) ? "  //  " : "  >>  ";
					const ImVec2 sk = tf->CalcTextSizeA(fs, FLT_MAX, 0, k.c_str()), sm = tf->CalcTextSizeA(fs, FLT_MAX, 0, mitte), so = tf->CalcTextSizeA(fs, FLT_MAX, 0, o.c_str());
					const float w = sk.x + sm.x + so.x + pad * 2;
					const float x = ds.x - fs * 0.8f - w + (1.0f - ein) * w * 0.3f;
					const bool ich = (z.fl & 3) != 0;
					dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + fs + pad), ich ? IM_COL32(60, 40, 0, static_cast<int>(170 * al)) : IM_COL32(0, 0, 0, static_cast<int>(140 * al)), fs * 0.2f);
					if (ich) dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + fs + pad), IM_COL32(255, 200, 70, static_cast<int>(200 * al)), fs * 0.2f, 1.5f);
					float cx = x + pad; const float cy = y + pad * 0.5f;
					auto txt = [&](const std::string& t2, ImU32 c, const ImVec2& sz) { dl->AddText(tf, fs, ImVec2(cx + 1, cy + 1), IM_COL32(0, 0, 0, static_cast<int>(200 * al)), t2.c_str()); dl->AddText(tf, fs, ImVec2(cx, cy), c, t2.c_str()); cx += sz.x; };
					const auto mitA = [&](ImU32 c) { return (c & 0x00FFFFFFu) | (static_cast<ImU32>(255 * al) << 24); };
					txt(k, mitA((z.fl & 1) ? IM_COL32(255, 210, 90, 255) : IM_COL32(120, 200, 255, 255)), sk);
					txt(mitte, mitA(IM_COL32(255, 90, 60, 255)), sm);
					txt(o, mitA((z.fl & 2) ? IM_COL32(255, 210, 90, 255) : IM_COL32(235, 235, 235, 255)), so);
					y += fs + pad + fs * 0.25f;
				}
				// scoreboard (hold Select on the pad or Tab on the keyboard) - replaces the game's own score screen in Online+.
				// Look of the in-game online lobby: dark navy panel, blue glowing edge, header bar with mode and map.
				const u32 b = ps2xosd::btns.load();
				static const bool tafelImmer = std::getenv("PS2XGS_TAFEL_IMMER") != nullptr;   // tests: always show it
				static long long tafelAuf = 0;   // ms the board was opened (fade/slide in)
				// 10 Dec: the own overlay scoreboard is retired (not native, looked off); Select/Tab open the game's own score
				// screen again. Kept only for tests (PS2XGS_TAFEL_IMMER).
				const bool tafelAn = tafelImmer && ps2xfeed::imMatch(); (void)b;
				if (!tafelAn) tafelAuf = 0;
				if (tafelAn)
				{
					if (!tafelAuf) tafelAuf = jetzt;
					const float ein = std::clamp(static_cast<float>(jetzt - tafelAuf) / 140.0f, 0.0f, 1.0f), einS = 1.0f - (1.0f - ein) * (1.0f - ein);
					const auto A = [&](ImU32 c2) { const ImU32 a2 = static_cast<ImU32>(static_cast<float>(c2 >> 24) * einS); return (c2 & 0x00FFFFFFu) | (a2 << 24); };
					struct E { std::string n; int k, d, su, serie, best; bool ich; };
					std::vector<E> e; size_t p0 = 0;
					while (p0 < tafel.size())
					{
						const size_t nl = tafel.find('\n', p0); const std::string l = tafel.substr(p0, nl == std::string::npos ? std::string::npos : nl - p0);
						p0 = nl == std::string::npos ? tafel.size() : nl + 1;
						std::vector<std::string> f; size_t q = 0;
						while (true) { const size_t t2 = l.find('\t', q); f.push_back(l.substr(q, t2 == std::string::npos ? std::string::npos : t2 - q)); if (t2 == std::string::npos) break; q = t2 + 1; }
						if (f.size() < 4) continue;
						auto zi = [&](size_t i) { return i < f.size() ? std::atoi(f[i].c_str()) : 0; };
						e.push_back({f[0], zi(1), zi(2), zi(4), zi(5), zi(6), f[3] == "1"});
					}
					std::vector<std::string> inf; { size_t q = 0; while (!tafelInfo.empty()) { const size_t t2 = tafelInfo.find('\t', q); inf.push_back(tafelInfo.substr(q, t2 == std::string::npos ? std::string::npos : t2 - q)); if (t2 == std::string::npos) break; q = t2 + 1; } }
					auto punkte = [](const E& x) { return x.k - x.su; };
					std::stable_sort(e.begin(), e.end(), [&](const E& x, const E& y2) { return punkte(x) != punkte(y2) ? punkte(x) > punkte(y2) : x.d < y2.d; });
					std::string meinName; { std::lock_guard<std::mutex> lk(m); meinName = cfg.onlineName; }
					if (meinName.empty()) meinName = "YOU";
					ImFont* kf = ps2xschrift::kopf(); if (!kf) kf = ImGui::GetFont();
					const float zh = fs * 1.62f, bw = std::min(ds.x * 0.88f, fs * 42.0f), x0 = (ds.x - bw) * 0.5f;
					const float kh = fs * 3.3f, sh = fs * 1.5f, fh = fs * 3.3f;   // header bar, column header, footer
					const size_t nz = std::max<size_t>(e.size(), 1);
					const float h = kh + sh + zh * nz + fs * 0.5f + fh;
					const float y0 = std::max(fs, (ds.y - h) * 0.42f) + (1.0f - einS) * fs * 1.2f, rd = fs * 0.5f;
					const ImU32 blau = IM_COL32(90, 150, 255, 255), hell = IM_COL32(150, 205, 255, 255), gold = IM_COL32(255, 205, 80, 255);
					// the match behind goes a little darker, soft glow around the panel, panel, edge
					dl->AddRectFilled(ImVec2(0, 0), ds, A(IM_COL32(2, 3, 10, 110)));
					for (int g = 4; g >= 1; --g) dl->AddRect(ImVec2(x0 - g * 2.0f, y0 - g * 2.0f), ImVec2(x0 + bw + g * 2.0f, y0 + h + g * 2.0f), A(IM_COL32(70, 120, 255, 14 + (4 - g) * 12)), rd + g * 2.0f, 2.5f);
					dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + h), A(IM_COL32(8, 10, 26, 238)), rd);
					dl->AddRectFilledMultiColor(ImVec2(x0 + 2, y0 + rd), ImVec2(x0 + bw - 2, y0 + kh), A(IM_COL32(28, 44, 110, 235)), A(IM_COL32(46, 30, 110, 235)), A(IM_COL32(18, 14, 52, 235)), A(IM_COL32(14, 20, 56, 235)));
					dl->AddRectFilled(ImVec2(x0 + 2, y0 + 2), ImVec2(x0 + bw - 2, y0 + rd + 1), A(IM_COL32(32, 42, 112, 235)), rd, ImDrawFlags_RoundCornersTop);
					dl->AddLine(ImVec2(x0 + 2, y0 + kh), ImVec2(x0 + bw - 2, y0 + kh), A(IM_COL32(110, 170, 255, 220)), 2.0f);
					dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + h), A(IM_COL32(96, 150, 255, 235)), rd, 2.0f);
					// header: mode (big) + map, right: rules + lobby (only for lobby matches; else a plain title)
					const std::string modus = inf.size() >= 2 && !inf[0].empty() ? inf[0] : std::string("SCOREBOARD");
					std::string modusG = modus; for (char& ch : modusG) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
					dl->AddText(kf, fs * 1.25f, ImVec2(x0 + fs + 1, y0 + fs * 0.42f + 1), A(IM_COL32(0, 0, 0, 200)), modusG.c_str());
					dl->AddText(kf, fs * 1.25f, ImVec2(x0 + fs, y0 + fs * 0.42f), A(IM_COL32(235, 242, 255, 255)), modusG.c_str());
					if (inf.size() >= 2) dl->AddText(tf, fs * 0.95f, ImVec2(x0 + fs, y0 + fs * 1.95f), A(hell), inf[1].c_str());
					else dl->AddText(tf, fs * 0.95f, ImVec2(x0 + fs, y0 + fs * 1.95f), A(hell), fmt::format("{} player{}", e.size(), e.size() == 1 ? "" : "s").c_str());
					auto rechtsT = [&](ImFont* f2, float gr, float xr, float yy2, ImU32 c2, const std::string& t2) { const ImVec2 sz = f2->CalcTextSizeA(gr, FLT_MAX, 0, t2.c_str()); dl->AddText(f2, gr, ImVec2(xr - sz.x, yy2), c2, t2.c_str()); };
					if (inf.size() >= 4) { rechtsT(tf, fs * 0.95f, x0 + bw - fs, y0 + fs * 0.55f, A(IM_COL32(225, 230, 245, 255)), inf[3]); rechtsT(tf, fs * 0.85f, x0 + bw - fs, y0 + fs * 1.95f, A(IM_COL32(150, 165, 205, 255)), inf[2]); }
					else { const int lv0 = ps2xstats::level(); rechtsT(tf, fs * 0.95f, x0 + bw - fs, y0 + fs * 1.2f, A(ps2xRangFarbe(lv0)), fmt::format("LV {}  {}", lv0, ps2xRang(lv0))); }
					// columns: place | player (+ score bar) | score | kills | deaths | K/D | streak | best   (numbers right aligned)
					const float xr[] = {x0 + bw - fs * 15.6f, x0 + bw - fs * 12.4f, x0 + bw - fs * 9.2f, x0 + bw - fs * 6.2f, x0 + bw - fs * 3.4f, x0 + bw - fs * 0.9f};
					const char* kopfz[] = {"SCORE", "KILLS", "DEATHS", "K/D", "STREAK", "BEST"};
					float yy = y0 + kh + fs * 0.35f;
					dl->AddText(tf, fs * 0.78f, ImVec2(x0 + fs * 3.1f, yy), A(IM_COL32(130, 145, 190, 255)), "PLAYER");
					for (int i = 0; i < 6; ++i) rechtsT(tf, fs * 0.78f, xr[i], yy, A(IM_COL32(130, 145, 190, 255)), kopfz[i]);
					yy = y0 + kh + sh;
					const int beste = e.empty() ? 0 : std::max(1, punkte(e.front()));
					int platz = 0; const E* ich = nullptr; int meinPlatz = 0;
					for (const auto& x : e)
					{
						++platz;
						const float ry0 = yy, ry1 = yy + zh - fs * 0.16f, rx0 = x0 + fs * 0.5f, rx1 = x0 + bw - fs * 0.5f;
						if (x.ich)
						{
							ich = &x; meinPlatz = platz;
							dl->AddRectFilledMultiColor(ImVec2(rx0, ry0), ImVec2(rx1, ry1), A(IM_COL32(120, 84, 0, 190)), A(IM_COL32(60, 44, 10, 60)), A(IM_COL32(60, 44, 10, 60)), A(IM_COL32(120, 84, 0, 190)));
							dl->AddRectFilled(ImVec2(rx0, ry0), ImVec2(rx0 + fs * 0.18f, ry1), A(gold));
						}
						else dl->AddRectFilled(ImVec2(rx0, ry0), ImVec2(rx1, ry1), A((platz & 1) ? IM_COL32(40, 52, 110, 70) : IM_COL32(24, 30, 70, 50)), fs * 0.15f);
						// place badge: gold, silver, bronze, then plain
						const ImU32 pf = platz == 1 ? IM_COL32(255, 205, 80, 255) : platz == 2 ? IM_COL32(200, 210, 225, 255) : platz == 3 ? IM_COL32(215, 140, 80, 255) : IM_COL32(70, 84, 140, 255);
						const ImVec2 pm(x0 + fs * 1.75f, (ry0 + ry1) * 0.5f);
						dl->AddCircleFilled(pm, fs * 0.58f, A(platz <= 3 ? pf : IM_COL32(26, 32, 70, 255)), 20);
						if (platz > 3) dl->AddCircle(pm, fs * 0.58f, A(pf), 20, 1.5f);
						{ const std::string pt = std::to_string(platz); const ImVec2 sz = tf->CalcTextSizeA(fs * 0.9f, FLT_MAX, 0, pt.c_str()); dl->AddText(tf, fs * 0.9f, ImVec2(pm.x - sz.x * 0.5f, pm.y - sz.y * 0.5f), A(platz <= 3 ? IM_COL32(18, 16, 30, 255) : IM_COL32(200, 210, 240, 255)), pt.c_str()); }
						const ImU32 c = x.ich ? gold : (platz == 1 ? IM_COL32(255, 244, 200, 255) : IM_COL32(228, 232, 245, 255));
						const float ty = ry0 + (zh - fs * 0.16f - fs) * 0.5f - fs * 0.12f;
						dl->AddText(tf, fs, ImVec2(x0 + fs * 3.1f, ty), A(c), (x.ich ? meinName : x.n).c_str());
						// score bar under the name: share of the leader's score
						const float bx0 = x0 + fs * 3.1f, bx1 = xr[0] - fs * 3.4f, by = ry1 - fs * 0.26f;
						if (bx1 > bx0 + fs)
						{
							const float ant = std::clamp(static_cast<float>(std::max(0, punkte(x))) / static_cast<float>(beste), 0.0f, 1.0f);
							dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + fs * 0.12f), A(IM_COL32(40, 50, 100, 200)), fs * 0.06f);
							if (ant > 0.0f) dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * ant, by + fs * 0.12f), A(x.ich ? gold : blau), fs * 0.06f);
						}
						const std::string sv[] = {std::to_string(punkte(x)), std::to_string(x.k), std::to_string(x.d),
							fmt::format("{:.2f}", x.d ? static_cast<float>(x.k) / x.d : static_cast<float>(x.k)), std::to_string(x.serie), std::to_string(x.best)};
						rechtsT(tf, fs * 1.15f, xr[0], ty - fs * 0.08f, A(c), sv[0]);   // (Michroma's zero reads as a box at this size)
						for (int i = 1; i < 6; ++i) rechtsT(tf, fs, xr[i], ty, A(i == 4 && x.serie >= 3 ? IM_COL32(255, 130, 70, 255) : (x.ich ? gold : IM_COL32(205, 212, 232, 255))), sv[i]);
						yy += zh;
					}
					if (e.empty()) dl->AddText(tf, fs, ImVec2(x0 + fs * 3.1f, yy + fs * 0.2f), A(IM_COL32(160, 165, 190, 255)), "Waiting for match data ...");
					// footer: own place, rank, XP bar
					const float fy = y0 + h - fh;
					dl->AddLine(ImVec2(x0 + fs, fy), ImVec2(x0 + bw - fs, fy), A(IM_COL32(90, 150, 255, 130)), 1.5f);
					const int lv = ps2xstats::level();
					const long long xp = ps2xstats::xp(), a0 = ps2xstats::xpFuer(lv), b0 = ps2xstats::xpFuer(lv + 1);
					static const char* kOrd[] = {"th", "st", "nd", "rd"};
					const std::string links = ich ? fmt::format("{}{} of {}", meinPlatz, kOrd[(meinPlatz % 100 >= 11 && meinPlatz % 100 <= 13) ? 0 : (meinPlatz % 10 <= 3 ? meinPlatz % 10 : 0)], e.size()) : std::string();
					if (!links.empty()) dl->AddText(kf, fs * 0.9f, ImVec2(x0 + fs, fy + fs * 0.5f), A(gold), links.c_str());
					const std::string rg = fmt::format("LV {}  {}", lv, ps2xRang(lv));
					const ImVec2 ls = kf->CalcTextSizeA(fs * 0.9f, FLT_MAX, 0, links.c_str());
					dl->AddText(tf, fs * 0.95f, ImVec2(x0 + fs + (links.empty() ? 0.0f : ls.x + fs * 1.2f), fy + fs * 0.55f), A(ps2xRangFarbe(lv)), rg.c_str());
					rechtsT(tf, fs * 0.9f, x0 + bw - fs, fy + fs * 0.55f, A(IM_COL32(190, 198, 222, 255)), lv >= 50 ? fmt::format("XP {}", xp) : fmt::format("XP {} / {}", xp, b0));
					const float bx0 = x0 + fs, bx1 = x0 + bw - fs, by = fy + fs * 2.0f;
					const float frac = lv >= 50 ? 1.0f : std::clamp(static_cast<float>(xp - a0) / static_cast<float>(std::max(1LL, b0 - a0)), 0.0f, 1.0f);
					dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + fs * 0.4f), A(IM_COL32(30, 36, 76, 255)), fs * 0.2f);
					if (frac > 0.0f) dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * frac, by + fs * 0.4f), A(ps2xRangFarbe(lv)), fs * 0.2f);
				}
			}
			{
				std::string tt; std::chrono::steady_clock::time_point ta;
				{ std::lock_guard<std::mutex> lk(ps2xhot::tm); tt = ps2xhot::toastText; ta = ps2xhot::toastAt; }
				const float age = std::chrono::duration<float>(std::chrono::steady_clock::now() - ta).count();
				if (!tt.empty() && age < 2.5f)
				{
					const float al = std::clamp((2.5f - age) / 0.5f, 0.0f, 1.0f);
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					const float fs = ImGui::GetFontSize();
					const ImVec2 ts = ImGui::CalcTextSize(tt.c_str());
					const ImVec2 p0(ImGui::GetIO().DisplaySize.x - ts.x - fs * 1.6f, fs * 1.2f);
					dl->AddRectFilled(ImVec2(p0.x - fs * 0.6f, p0.y - fs * 0.4f), ImVec2(p0.x + ts.x + fs * 0.6f, p0.y + ts.y + fs * 0.4f), IM_COL32(10, 10, 8, static_cast<int>(170 * al)), fs * 0.3f);
					dl->AddText(p0, IM_COL32(245, 222, 160, static_cast<int>(255 * al)), tt.c_str());
				}
			}
			static const bool hinweisAus = std::getenv("TS2_LAUNCHER") != nullptr;   // launcher users got the hint after the setup
			if (t < 15.0f && !hinweisAus)
			{
				const float a = std::clamp((15.0f - t) / 2.0f, 0.0f, 1.0f);
				const char* txt = tr("Menu: F1   |   Gamepad: Select + Start (or Guide)");
				ImDrawList* dl = ImGui::GetForegroundDrawList();
				const float fs = ImGui::GetFontSize();
				const ImVec2 ts = ImGui::CalcTextSize(txt);
				const ImVec2 p0(fs * 1.2f, ImGui::GetIO().DisplaySize.y - ts.y - fs * 1.6f);
				dl->AddRectFilled(ImVec2(p0.x - fs * 0.6f, p0.y - fs * 0.4f), ImVec2(p0.x + ts.x + fs * 0.6f, p0.y + ts.y + fs * 0.4f), IM_COL32(10, 10, 8, static_cast<int>(170 * a)), fs * 0.3f);
				dl->AddText(p0, IM_COL32(245, 222, 160, static_cast<int>(255 * a)), txt);
			}
			// Menu cursor (mouse in the game's own menus): the system pointer stays hidden over the game window, this small
			// dart in the cool blue of the game's menus marks where the mouse is. Only while the game shows a menu, the mouse
			// is not captured, it moved within the last 4 s and no gamepad/keyboard was used since - it never sits over the
			// game picture during play. PS2X_MENUE_ZEIGER=0 = no cursor.
			{
				static const bool zeigerAn = [] { const char* e = std::getenv("PS2X_MENUE_ZEIGER"); return !(e && *e == '0'); }();
				const long long jetzt = ps2xin::jetztMs(), bewegt = ps2xin::menuZeigerMs.load();
				const int mx = mouseX.load(), my = mouseY.load();
				const ImVec2 ds = ImGui::GetIO().DisplaySize;
				if (zeigerAn && ps2xin::menuMausAn() && !ps2xin::mausGefangen.load() && jetzt - bewegt < 4000 &&
				    ps2xin::padAktivMs.load() < bewegt && mx >= 0 && my >= 0 && mx < ds.x && my < ds.y)
				{
					ImDrawList* dl = ImGui::GetForegroundDrawList();
					const float L = std::max(20.0f, ds.y * 0.034f);
					const float al = std::clamp((4000.0f - static_cast<float>(jetzt - bewegt)) / 600.0f, 0.0f, 1.0f);   // fades out when idle
					const ImVec2 o(static_cast<float>(mx), static_cast<float>(my));
					auto P = [&](float x, float y) { return ImVec2(o.x + x * L, o.y + y * L); };
					const ImVec2 spitze = P(0, 0), rechts = P(0.92f, 0.40f), kerbe = P(0.42f, 0.42f), unten = P(0.40f, 0.92f);
					const ImVec2 rand[4] = {spitze, rechts, kerbe, unten};
					const int a = static_cast<int>(255 * al);
					dl->AddQuad(rand[0], rand[1], rand[2], rand[3], IM_COL32(60, 190, 255, a / 3), std::max(5.0f, L * 0.34f));   // soft glow
					dl->AddQuad(rand[0], rand[1], rand[2], rand[3], IM_COL32(8, 20, 38, a), std::max(2.5f, L * 0.14f));     // dark edge for contrast
					// both windings, so the anti-aliased fill shows whatever the vertex order
					dl->AddTriangleFilled(spitze, rechts, kerbe, IM_COL32(215, 242, 255, a));
					dl->AddTriangleFilled(spitze, kerbe, rechts, IM_COL32(215, 242, 255, a));
					dl->AddTriangleFilled(spitze, kerbe, unten, IM_COL32(140, 208, 250, a));
					dl->AddTriangleFilled(spitze, unten, kerbe, IM_COL32(140, 208, 250, a));
					dl->AddQuad(rand[0], rand[1], rand[2], rand[3], IM_COL32(90, 205, 255, a), std::max(1.0f, L * 0.05f));   // cyan rim
					dl->AddLine(spitze, kerbe, IM_COL32(255, 255, 255, a), std::max(1.0f, L * 0.05f));                       // facet line
				}
			}
			return;
		}
		feedInput();
		if (!styled) { style(); styled = true; }

		ImGuiIO& io = ImGui::GetIO();
		const ImVec2 ds = io.DisplaySize;
		// Hintergrund abdunkeln
		ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(8, 8, 6, 150));
		// 15 Dec 2026 (user: the F1 window must be resizable): it opens centred at a calm default size (smaller than before,
		// it filled ultrawide screens), can be dragged at the edges and corners and moved; the size is kept while the game runs.
		const float gs = ImGuiManager::GetGlobalScale();
		const float w0 = std::min(ds.x * 0.62f, 1100.0f * gs), h0 = std::min(ds.y * 0.80f, 760.0f * gs);
		ImGui::SetNextWindowPos(ImVec2(ds.x * 0.5f, ds.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(w0, h0), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(ds.x, 560.0f * gs), std::min(ds.y, 380.0f * gs)), ds);
		// 11 Dec 2026 (menu overhaul, user: "too crowded"): calm dark blue with the TS2 yellow, side bar instead of tabs
		const ImVec4 mGelb(0.949f, 0.706f, 0.227f, 1.0f), mGrund(0.043f, 0.059f, 0.090f, 0.97f), mFeld(0.102f, 0.133f, 0.192f, 1.0f), mFeldH(0.149f, 0.196f, 0.278f, 1.0f);
		const ImVec4 mText(0.91f, 0.925f, 0.953f, 1.0f), mGrau(0.56f, 0.61f, 0.69f, 1.0f), mLinie(0.122f, 0.165f, 0.231f, 1.0f);
		const std::pair<ImGuiCol, ImVec4> kFarben[] = {{ImGuiCol_WindowBg, mGrund}, {ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0)}, {ImGuiCol_PopupBg, ImVec4(0.055f, 0.078f, 0.125f, 0.98f)},
			{ImGuiCol_Border, mLinie}, {ImGuiCol_Separator, mLinie}, {ImGuiCol_Text, mText}, {ImGuiCol_TextDisabled, mGrau},
			{ImGuiCol_FrameBg, mFeld}, {ImGuiCol_FrameBgHovered, mFeldH}, {ImGuiCol_FrameBgActive, mFeldH},
			{ImGuiCol_Button, mFeld}, {ImGuiCol_ButtonHovered, mFeldH}, {ImGuiCol_ButtonActive, ImVec4(0.80f, 0.58f, 0.16f, 1.0f)},
			{ImGuiCol_CheckMark, mGelb}, {ImGuiCol_SliderGrab, mGelb}, {ImGuiCol_SliderGrabActive, ImVec4(1.0f, 0.82f, 0.48f, 1.0f)},
			{ImGuiCol_Header, mFeld}, {ImGuiCol_HeaderHovered, mFeldH}, {ImGuiCol_HeaderActive, mFeldH}, {ImGuiCol_NavCursor, mGelb},
			{ImGuiCol_TableRowBgAlt, ImVec4(1, 1, 1, 0.03f)}, {ImGuiCol_TableHeaderBg, mFeld}, {ImGuiCol_TableBorderStrong, mLinie}, {ImGuiCol_TableBorderLight, mLinie}, {ImGuiCol_PlotHistogram, mGelb}, {ImGuiCol_ScrollbarGrab, mFeldH}};
		for (const auto& f : kFarben) ImGui::PushStyleColor(f.first, f.second);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetFontSize() * 0.7f, ImGui::GetFontSize() * 0.55f));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetFontSize() * 0.6f, ImGui::GetFontSize() * 0.32f));
		ImGui::Begin("##ps2xmenu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
		const float w = ImGui::GetWindowSize().x, h = ImGui::GetWindowSize().y;
		// The content is laid out for the full UI scale; a smaller window shrinks the text so every row still fits.
		const float menuFit = std::min(1.0f, std::min(h / (820.0f * gs), w / (980.0f * gs)));
		if (menuFit < 0.999f) menuFontScale(menuFit);

		Cfg c;
		{ std::lock_guard<std::mutex> lk(m); c = cfg; }
		const Cfg before = c;
		bool closeReq = false, quitReq = false;
		// TS2 packages: English (US) is the default for everything; German only when chosen. Other games keep "auto".
		sprache.store(c.lang < 0 ? (std::strcmp(cfgName(), "ts2-recomp") == 0 ? 0 : spracheAuto()) : c.lang);

		if (s_hubModus)
		{
			ImGui::SetCursorPos(ImVec2(ImGui::GetFontSize() * 1.2f, ImGui::GetFontSize() * 1.0f)); ImGui::BeginChild("##hubrand", ImVec2(-ImGui::GetFontSize() * 1.2f, -ImGui::GetFontSize() * 0.8f), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
			// ---- Online+ hub (opened from the game's main menu item "Online+") ----
			const ImVec4 gold(1.00f, 0.80f, 0.32f, 1.0f), cyan(0.42f, 0.86f, 1.00f, 1.0f);
			ImGui::PushFont(ps2xschrift::text(), ImGui::GetFontSize() * 1.2f);
			ImGui::PushFont(ps2xschrift::kopf(), ImGui::GetFontSize() * 1.9f);
			ImGui::TextColored(cyan, "ONLINE");
			ImGui::SameLine(0, 0);
			ImGui::TextColored(gold, "+");
			ImGui::PopFont();
			ImGui::SameLine(0, ImGui::GetFontSize() * 1.5f);
			{
				const int lv = ps2xstats::level();
				ImGui::BeginGroup();
				ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.5f));
				ImGui::TextColored(gold, "%s %d", tr("Level"), lv);
				ImGui::SameLine();
				ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ps2xRangFarbe(lv)), "%s", ps2xRang(lv));
				ImGui::EndGroup();
			}
			ps2xGrauUmbruch(tr("TimeSplitters 2 Online+ - online play, progression and extra impact."));
			ImGui::Spacing();
			static int seite = 0;
			// PS2XGS_DEMO=<bot match code> (showcase recordings): show every hub page for a moment, then start that bot match
			static const int demoCode = [] { const char* e = std::getenv("PS2XGS_DEMO"); return e ? std::atoi(e) : 0; }();
			static double demoAb = -1.0; static bool demoFertig = false; static bool demoStart = false;
			if (demoCode > 0 && !demoFertig)
			{
				if (demoAb < 0) demoAb = ImGui::GetTime();
				const double d = ImGui::GetTime() - demoAb;
				const int folge[] = {2, 3, 1, 0};
				const int i = static_cast<int>(d / 2.6);
				if (i < 4) seite = folge[i]; else { demoFertig = true; demoStart = true; }
			}
			const char* seiten[] = {tr("BOT MATCH"), tr("PLAY ONLINE"), tr("PROFILE & STATS"), tr("SETTINGS"), tr("ONLINE CO-OP")};
			const int kOrdnung[] = {0, 4, 1, 2, 3};   // tab order on screen: bot match, co-op, online, profile, settings
			const float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 4) / 5.0f;
			for (int k = 0; k < 5; ++k)
			{
				const int i = kOrdnung[k];
				if (k) ImGui::SameLine();
				const bool akt = seite == i;
				ImGui::PushStyleColor(ImGuiCol_Button, akt ? ImVec4(0.16f, 0.36f, 0.62f, 1.0f) : ImVec4(0.10f, 0.12f, 0.20f, 0.95f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.46f, 0.78f, 1.0f));
				ImGui::PushFont(ps2xschrift::kopf(), ImGui::GetFontSize() * 0.85f);
				if (ImGui::Button(seiten[i], ImVec2(bw, ImGui::GetFontSize() * 2.0f))) seite = i;
				ImGui::PopFont();
				ImGui::PopStyleColor(2);
			}
			ImGui::Spacing();
			const float fussH = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
			ImGui::BeginChild("##hub", ImVec2(0, -fussH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground); if (menuFit < 0.999f) menuFontScale(menuFit);
			if (seite == 0)
			{
				static int modus = 0, karte = 0, botSet = 0;
				if (demoCode > 0) { const int v = demoCode - 1; karte = v & 15; modus = (v >> 4) % 3; botSet = std::min((v >> 4) / 3, kBotSetsN - 1); }
				const char* kModi[] = {"Deathmatch", "Team Deathmatch", "Capture the Bag"};
				ImGui::TextWrapped("%s", tr("Jump straight into a match against bots. Pick a mode and a map, the game sets everything up for you."));
				ImGui::Spacing();
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
				combo(tr("Mode"), &modus, kModi, 3);
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
				const bool ctb = (modus == 2);
				const int kartenN = ctb ? kBotKartenCtbN : kBotKartenN;
				if (karte >= kartenN) karte = 0;
				combo(tr("Map"), &karte, ctb ? kBotKartenCtb : kBotKarten, kartenN);
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
				combo(tr("Opponents"), &botSet, kBotSets, kBotSetsN);
				ImGui::Spacing();
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.85f, 0.45f, 0.10f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.58f, 0.18f, 1.0f));
				ImGui::PushFont(ps2xschrift::kopf(), ImGui::GetFontSize() * 1.0f);
				if (ImGui::Button(tr("START BOT MATCH"), ImVec2(ImGui::GetFontSize() * 14, ImGui::GetFontSize() * 2.2f)))
				{
					botAnfrage.store(1 + (botSet * 3 + modus) * 16 + karte);
					closeReq = true;
				}
				if (demoStart) { demoStart = false; botAnfrage.store(demoCode); closeReq = true; }
				ImGui::PopFont();
				ImGui::PopStyleColor(2);
				ps2xGrauUmbruch(tr("Don't touch the controller for a few seconds while the menus run."));
				ps2xGrauUmbruch(tr("* = has to be unlocked in the game first (Arcade League / Challenge)."));
			}
			else if (seite == 4) koop::seite();
			else if (seite == 1)
			{
				if (online::aktiv()) onlineTab(c, closeReq);
				else ImGui::TextWrapped("%s", tr("Online play is not available in this start mode."));
			}
			else if (seite == 2)
			{
				const int lv = ps2xstats::level(); const long long x = ps2xstats::xp();
				const long long a0 = ps2xstats::xpFuer(lv), b0 = ps2xstats::xpFuer(lv + 1);
				ImGui::PushFont(ps2xschrift::kopf(), ImGui::GetFontSize() * 1.3f);
				ImGui::TextColored(gold, "%s %d", tr("Level"), lv);
				ImGui::SameLine(0, ImGui::GetFontSize() * 0.8f);
				ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ps2xRangFarbe(lv)), "%s", ps2xRang(lv));
				ImGui::PopFont();
				if (lv < 50) ImGui::TextDisabled("%s %s (%s %d)", tr("Next rank:"), ps2xRang(std::min(50, (lv / 5 + 1) * 5)), tr("Level"), std::min(50, (lv / 5 + 1) * 5));
				ImGui::ProgressBar(lv >= 50 ? 1.0f : static_cast<float>(x - a0) / static_cast<float>(std::max(1LL, b0 - a0)), ImVec2(-1, ImGui::GetFontSize() * 1.4f),
					fmt::format("{} / {} XP", x, lv >= 50 ? x : b0).c_str());
				ImGui::Spacing();
				if (ImGui::BeginTable("##stats", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
				{
					auto zeile = [](const char* k, const std::string& v) { ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(k); ImGui::TableNextColumn(); ImGui::TextUnformatted(v.c_str()); };
					zeile(tr("Kills"), std::to_string(ps2xstats::kills()));
					zeile(tr("Hits"), std::to_string(ps2xstats::hits()));
					zeile(tr("Total XP"), std::to_string(x));
					zeile(tr("XP to next level"), lv >= 50 ? std::string("-") : std::to_string(b0 - x));
					ImGui::EndTable();
				}
				ImGui::Spacing();
				ps2xGrauUmbruch(tr("Hit +10 XP, kill +100 XP. Saved locally; online servers will track it later."));
			}
			else
			{
				ImGui::Spacing();
				ps2xGrauUmbruch(tr("All other settings: F1 during the game."));
			}
			ImGui::EndChild();
			ImGui::Separator();
			const float bw2 = ImGui::CalcTextSize(tr("  Back to main menu  ")).x + ImGui::GetStyle().FramePadding.x * 2;
			ImGui::SetCursorPosX(ImGui::GetWindowWidth() - bw2 - ImGui::GetStyle().WindowPadding.x);
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.45f, 0.22f, 0.95f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.65f, 0.30f, 1.0f));
			if (ImGui::Button(tr("  Back to main menu  "))) closeReq = true;
			ImGui::PopStyleColor(2);
			ImGui::PopFont();
			ImGui::EndChild();
		}
		else
		{
		const auto head = [](const char* t) { ImGui::Spacing(); ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 1.4f); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.949f, 0.706f, 0.227f, 1.0f)); ImGui::SeparatorText(t); ImGui::PopStyleColor(); ImGui::PopFont(); };
		const auto hilfe = [](const char* t) { if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", t); };
		const bool istTs2 = std::strcmp(cfgName(), "ts2-recomp") == 0;
		// pages of the side bar (0 graphics, 1 picture, 2 controls, 3 sound, 4 Crystal Cut, 5 textures, 6 Online+, 7 online, 8 co-op, 9 save data)
		static int s_seite = [] { const char* e = std::getenv("PS2XGS_MENU_SEITE"); return e ? std::atoi(e) : 0; }();   // test runs: open on page n
		struct MSeite { int id; const char* name; bool da; };
		const MSeite kSeiten[] = {{0, tr("Graphics"), true}, {1, tr("Picture"), true}, {2, tr("Controls"), true}, {3, tr("Sound"), true},
			{4, "Crystal Cut", istTs2}, {5, tr("Textures"), true}, {6, "Online+", onlinePlus()}, {7, tr("Online"), online::aktiv()},
			{8, tr("Online Co-op"), online::aktiv() && istTs2}, {9, tr("Save data"), true}};
		{ bool ok = false; for (const auto& e : kSeiten) if (e.id == s_seite && e.da) ok = true; if (!ok) s_seite = 0; }
		const float fussH = ImGui::GetFontSize() * 3.0f;
		const float leisteW = std::max(ImGui::GetFontSize() * 11.0f, ImGui::GetWindowWidth() * 0.21f);
		const ImVec2 wp = ImGui::GetWindowPos();
		ImGui::GetWindowDrawList()->AddRectFilled(wp, ImVec2(wp.x + leisteW, wp.y + ImGui::GetWindowHeight()), IM_COL32(14, 20, 32, 255), 6.0f, ImDrawFlags_RoundCornersLeft);
		ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x + leisteW, wp.y), ImVec2(wp.x + leisteW, wp.y + ImGui::GetWindowHeight()), IM_COL32(31, 42, 59, 255));
		ImGui::SetCursorPos(ImVec2(0, ImGui::GetFontSize() * 1.4f));
		ImGui::BeginChild("##leiste", ImVec2(leisteW, -fussH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
		{
			if (menuFit < 0.999f) menuFontScale(menuFit);
			ImGui::SetCursorPosX(ImGui::GetFontSize() * 1.4f);
			ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 2.6f);
			ImGui::TextColored(mGelb, "%s", tr("PAUSE"));
			ImGui::PopFont();
			ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.6f));
			ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 1.85f);
			ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
			ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetFontSize() * 1.0f, ImGui::GetFontSize() * 0.3f));
			for (const auto& e : kSeiten)
			{
				if (!e.da) continue;
				const bool akt = s_seite == e.id;
				ImGui::PushStyleColor(ImGuiCol_Button, akt ? mGelb : ImVec4(0, 0, 0, 0));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, akt ? mGelb : mFeld);
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, mGelb);
				ImGui::PushStyleColor(ImGuiCol_Text, akt ? ImVec4(0.043f, 0.059f, 0.090f, 1.0f) : ImVec4(0.67f, 0.71f, 0.77f, 1.0f));
				std::string lbl = e.name; for (auto& ch : lbl) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
				if (ImGui::Button((lbl + "##s" + std::to_string(e.id)).c_str(), ImVec2(-1, ImGui::GetFontSize() * 1.6f))) s_seite = e.id;
				ImGui::PopStyleColor(4);
			}
			ImGui::PopStyleVar(4);
			ImGui::PopFont();
		}
		ImGui::EndChild();
		// content: page title, then the page (scrolls); the footer stays
		ImGui::SetCursorPos(ImVec2(leisteW + ImGui::GetFontSize() * 2.0f, ImGui::GetFontSize() * 1.4f));
		ImGui::BeginChild("##inhalt", ImVec2(-ImGui::GetFontSize() * 1.6f, -fussH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground); if (menuFit < 0.999f) menuFontScale(menuFit);
		{
			const char* titel = ""; for (const auto& e : kSeiten) if (e.id == s_seite) titel = e.name;
			std::string t = titel; for (auto& ch : t) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
			ImGui::PushFont(ps2xschrift::fett(), ImGui::GetFontSize() * 3.0f);
			ImGui::TextUnformatted(t.c_str());
			ImGui::PopFont();
			ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.2f));
		}
		ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.42f);
		ImGui::PushFont(ps2xschrift::text(), ImGui::GetFontSize() * 1.6f);   // TS2-like type for the settings themselves
		{
			if (s_seite == 0)
			{
				{
					// four preset cards (title + one line); the active one is framed in yellow
					struct Karte { const char* t; const char* u; int id; };
					const Karte kK[] = {{tr("Remaster"), tr("3x sharp, effects on"), 0}, {tr("1440p performance"), tr("1x plus FSR, Deck and laptop"), 1}, {tr("Original"), tr("like on the PS2"), 2}, {tr("Weak PC"), tr("1x, no filters"), 3}};
					const auto aktiv = [&](int id) { switch (id) { case 0: return c.scale == 3 && c.fsr == 0 && c.cas == 1 && c.tv == 0; case 1: return c.scale == 1 && c.fsr == 3 && c.cas == 0; case 2: return c.scale == 1 && c.fsr == 0 && c.tv == 5; default: return c.scale == 1 && c.fsr == 0 && c.cas == 0 && c.tv == 0; } };
					const float sp = ImGui::GetStyle().ItemSpacing.x, kw = (ImGui::GetContentRegionAvail().x - sp * 3) / 4.0f, kh = ImGui::GetFontSize() * 4.0f;
					for (const auto& k : kK)
					{
						if (k.id) ImGui::SameLine();
						const ImVec2 p0 = ImGui::GetCursorScreenPos();
						ImGui::PushID(k.id);
						const bool klick = ImGui::InvisibleButton("##karte", ImVec2(kw, kh));
						const bool hov = ImGui::IsItemHovered() || ImGui::IsItemFocused(), an = aktiv(k.id);
						ImDrawList* dl = ImGui::GetWindowDrawList();
						dl->AddRectFilled(p0, ImVec2(p0.x + kw, p0.y + kh), ImGui::GetColorU32(hov ? mFeldH : mFeld), 6.0f);
						dl->AddRect(p0, ImVec2(p0.x + kw, p0.y + kh), ImGui::GetColorU32(an ? mGelb : mLinie), 6.0f, 2.0f);
						// 15 Dec 2026 (F1 photo: "1440P PERFO", "2x sharp, effects on" cut off): title and line shrink to the card width
						const float fs0 = ImGui::GetFontSize(), rand = fs0 * 0.6f, platz = kw - 2.0f * rand;
						std::string tt = k.t; for (auto& ch : tt) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
						ImGui::PushFont(ps2xschrift::fett(), fs0 * 1.75f);
						const float tw = ImGui::CalcTextSize(tt.c_str()).x; ImGui::PopFont();
						const float tf = fs0 * 1.75f * std::min(1.0f, platz / std::max(1.0f, tw));
						ImGui::PushFont(ps2xschrift::fett(), tf);
						dl->AddText(ImVec2(p0.x + rand, p0.y + fs0 * 0.35f), ImGui::GetColorU32(mText), tt.c_str());
						ImGui::PopFont();
						const float uw = ImGui::CalcTextSize(k.u).x, uf = fs0 * std::min(1.0f, platz / std::max(1.0f, uw));
						ImGui::PushFont(nullptr, uf);
						dl->AddText(ImVec2(p0.x + rand, p0.y + kh - fs0 * 1.6f), ImGui::GetColorU32(mGrau), k.u);
						ImGui::PopFont();
						ImGui::PopID();
						if (!klick) continue;
						switch (k.id)
						{
						case 0: c.scale = 3; c.fsr = 0; c.upscale = 3; c.autoMax = 0; c.aniso = 16; c.filter = 2; c.cas = 1; c.casSharp = 25; c.fxaa = false; c.tv = 0; c.shadeboost = false; c.dither = 0; c.camBlur = 0; c.nachzieh = 0; c.scope = 0; c.aspect = 4; break;
						case 1: c.scale = 1; c.fsr = 3; c.cas = 0; c.fxaa = false; c.tv = 0; c.shadeboost = false; c.aniso = 4; c.filter = 2; break;
						case 2: c.scale = 1; c.fsr = 0; c.upscale = 1; c.aniso = 0; c.filter = 2; c.cas = 0; c.fxaa = false; c.tv = 5; c.shadeboost = false; c.aspect = 2; c.dither = 2; c.camBlur = 1; c.nachzieh = 1; c.scope = 0; c.padModern = 0; c.padSens = 100; c.unlockAll = 0; break;
						default: c.scale = 1; c.fsr = 0; c.upscale = 1; c.autoMax = 0; c.aniso = 0; c.filter = 2; c.cas = 0; c.fxaa = false; c.tv = 0; c.shadeboost = false; c.dither = 0; break;
						}
					}
				}
				head(tr("Picture size"));
				static const char* kAspEn[] = {"16:9 widescreen (more view)", "As set in the game's options", "4:3 original", "Fill window (stretched)", "Fit any screen (16:9, 16:10, 21:9, 32:9)"};
				static const char* kAspDe[] = {"16:9 Breitbild (mehr Sichtfeld)", "Wie im Spiel-Optionsmenue", "4:3 Original", "Fenster fuellen (gestreckt)", "Passt zu jedem Bildschirm (16:9, 16:10, 21:9, 32:9)"};
				combo(tr("Aspect ratio"), &c.aspect, sprache.load() == 1 ? kAspDe : kAspEn, std::getenv("PS2XGS_ASPECT_FIT") ? 5 : 4);   // 20 Dec: "fit any screen" held back
				if (std::strcmp(cfgName(), "ts2-recomp") == 0)
				{
					// 20 Dec 2026 (user: "FOV completely out as an option, that comes later"): the slider is hidden again, the game
					// side holds 60 (TS2_FOV_MENU=1 reads the menu value again for research). The value in the settings file stays.
					ps2xGrauUmbruch(tr("Field of view: 60 (original). The slider comes back in a later update."));
				}
				if (c.aspect != before.aspect)
					ps2xGrauUmbruch(tr("Takes full effect after the next area change or restart."));
				head(tr("Renderer"));
				{
					// The own GPU renderer draws the GS commands itself, pixel exact to the PS2 at native resolution, and
					// adds what PCSX2 cannot do for this game: real anti-aliasing and more pictures per second.
					hilfe(tr("Draws the game on the GPU exactly like the PS2, with real anti-aliasing and more pictures per second."));
					if (c.eigenR)
					{
						static const char* kAaEn[] = {"Off", "4x", "8x"};
						static const char* kAaDe[] = {"Aus", "4x", "8x"};
						int ai = c.kanten == 8 ? 2 : c.kanten == 4 ? 1 : 0;
						if (combo(tr("Anti-aliasing"), &ai, sprache.load() == 1 ? kAaDe : kAaEn, 3)) c.kanten = ai == 2 ? 8 : ai == 1 ? 4 : 0;
						static const int kHz[] = {60, 120, 144, 165, 240};
						static const char* kHzEn[] = {"60 (like the PS2)", "120", "144", "165", "240"};
						static const char* kHzDe[] = {"60 (wie PS2)", "120", "144", "165", "240"};
						int hi = 0; for (int i = 0; i < 5; ++i) if (c.fensterHz == kHz[i]) hi = i;
						if (combo(tr("Pictures per second"), &hi, sprache.load() == 1 ? kHzDe : kHzEn, 5)) c.fensterHz = kHz[hi];
						static const char* kFsrEn[] = {"Off", "2x", "3x"};
						static const char* kFsrDe[] = {"Aus", "2x", "3x"};
						int fi = c.fsr == 3 ? 2 : c.fsr == 2 ? 1 : 0;
						if (combo(tr("AMD FSR 1 upscaling"), &fi, sprache.load() == 1 ? kFsrDe : kFsrEn, 3)) c.fsr = fi == 2 ? 3 : fi == 1 ? 2 : 0;
						// 17 Dec 2026 (user: the Vulkan switch only confuses): no Graphics API row; the own renderer always runs on OpenGL
						// until the new renderer has its Vulkan version. grafik_api in the settings file is kept but not used.
						static const char* kScaleEn[] = {"1x (512x448, like PS2)", "2x (1024x896)", "3x (1536x1344)", "4x (2048x1792)"};
						static const char* kScaleDe[] = {"1x (512x448, wie PS2)", "2x (1024x896)", "3x (1536x1344)", "4x (2048x1792)"};
						// 15 Dec 2026 (user: "crooked numbers", two resolution settings): one setting. The renderer reads "aufloesung"
						// first, so this row shows and writes both; the frame size row under Advanced is for the classic graphics only.
						int si = std::clamp((c.upscale >= 1 && c.upscale <= 4) ? c.upscale : c.scale, 1, 4) - 1;
						if (combo(tr("Internal resolution"), &si, sprache.load() == 1 ? kScaleDe : kScaleEn, 4)) { c.scale = si + 1; c.upscale = si + 1; c.autoMax = 0; }
						if (c.scale >= 2) ps2xGrauUmbruch(tr("Every PS2 pixel is drawn as 4, 9 or 16 real pixels: more detail, no upscaler. The PS2 pixel the game reads stays exact."));
						if (c.fensterHz > 60)
						{
							static const char* kZwEn[] = {"Off", "Interpolate (smoothest)", "Extrapolate (no added delay)"};
							static const char* kZwDe[] = {"Aus", "Interpolieren (am fluessigsten)", "Extrapolieren (keine Zusatzverzoegerung)"};
							combo(tr("In-between frames"), &c.zwischen, sprache.load() == 1 ? kZwDe : kZwEn, 3);
							hilfe(tr("The game runs at 60. The renderer builds the pictures in between from the moving geometry. Interpolate shows them one frame later, extrapolate predicts them."));
						}
					}
					if (c.eigenR != before.eigenR || c.kanten != before.kanten || c.fensterHz != before.fensterHz || c.zwischen != before.zwischen || c.fsr != before.fsr || c.api != before.api || c.scale != before.scale)
						ps2xGrauUmbruch(tr("Applies on the next start."));
				}
				head(tr("Window"));
				schalter(tr("Fullscreen"), &c.fullscreen);
				schalter(tr("V-Sync"), &c.vsync);
				schalter(tr("Show FPS"), &c.showFps);
				schalter(tr("Open this menu at start"), &c.startMenu);
				{
					// Menu key besides F1 (and the Guide button / Select + Start). ESC always closes the open menu.
					const char* kMt[] = {tr("F1 only"), "ESC", "F2", "F3", "F4", "^ / `"};
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.f);
					combo(tr("Extra menu key (besides F1)"), &c.menuTaste, kMt, 6);
				}
				schalter(tr("Input overlay (debug)"), &c.showInput);
				{ bool mh = c.mmHilfe != 0; if (schalter(tr("MapMaker key help (keyboard)"), &mh)) c.mmHilfe = mh ? 1 : 0; }
				ImGui::Spacing();
				if (ImGui::CollapsingHeader(tr("Advanced: frame size, texture filtering")))
				{
				static const char* kRes[] = {"1x  original (512x448)", "2x  (~720p)", "3x  (~1080p)", "4x  (~1440p)", "5x", "6x  (~4K)", "7x", "8x  (~5K)", "Auto (best for this screen, smooth edges)"};
				int r = c.upscale - 1;
				if (!c.eigenR && combo(tr("Internal resolution"), &r, kRes, 9)) { c.upscale = r + 1; c.autoMax = 0; }   // classic graphics only (the own renderer row above sets both)
				static const char* kFiltEn[] = {"Pixelated (nearest)", "Bilinear (always)", "Bilinear (as PS2)", "Bilinear (no sprites)"};
				static const char* kFiltDe[] = {"Pixelig (Nearest)", "Bilinear (immer)", "Bilinear (wie PS2)", "Bilinear (ohne Sprites)"};
				combo(tr("Texture filtering"), &c.filter, sprache.load() == 1 ? kFiltDe : kFiltEn, 4);
				static const char* kAniEn[] = {"Off", "2x", "4x", "8x", "16x"};
				static const char* kAniDe[] = {"Aus", "2x", "4x", "8x", "16x"};
				int ai = c.aniso == 0 ? 0 : c.aniso == 2 ? 1 : c.aniso == 4 ? 2 : c.aniso == 8 ? 3 : 4;
				if (combo(tr("Anisotropic filtering"), &ai, sprache.load() == 1 ? kAniDe : kAniEn, 5)) c.aniso = ai == 0 ? 0 : (1 << ai);
				static const char* kTriEn[] = {"Automatic", "As PS2", "Forced (recommended with texture packs)"};
				static const char* kTriDe[] = {"Automatisch", "Wie PS2", "Erzwungen (empfohlen mit Texturpaketen)"};
				combo(tr("Trilinear filtering"), &c.tri, sprache.load() == 1 ? kTriDe : kTriEn, 3);
				}
			}
			if (s_seite == 1)
			{
				{
					bool nz = c.nachzieh != 0;
					if (schalter(tr("Original frame blending (ghosting when turning)"), &nz)) c.nachzieh = nz ? 1 : 0;
					hilfe(tr("The PS2 game blends the previous frame half over the new one. Off = clear picture."));
				}
				{
					bool dn = c.camBlur != 0;
					if (schalter(tr("Original haze overlay (double image in the distance)"), &dn)) c.camBlur = dn ? 1 : 0;
					hilfe(tr("The PS2 game lays a stretched copy of the picture over the screen. At higher resolutions it looks like a second, shifted image. Off = clear picture."));
				}
				{
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					regler(tr("Red tint when hit"), &c.reizarm, 0, 100, "%d %%");
					hilfe(tr("0 % = no red flash over the picture when you get hit (calmer, low stimulus). 100 % = original."));
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					regler(tr("Health arc when hit"), &c.lebensbogen, 0, 100, "%d %%");
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					regler(tr("Muzzle flash"), &c.muendung, 0, 100, "%d %%");
					hilfe(tr("0 % = no bright flash at the gun when you shoot (low stimulus). 100 % = original."));
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					regler(tr("Explosions"), &c.explosion, 0, 100, "%d %%");
					hilfe(tr("Lower = softer explosion flash and fireballs (low stimulus). 100 % = original."));
					bool ws = c.weichSchnitt != 0;
					if (schalter(tr("Soft scene cuts"), &ws)) c.weichSchnitt = ws ? 1 : 0;
					hilfe(tr("Hard camera cuts fade in from dark over a moment instead of jumping in one frame (low stimulus)."));
				}
				{
					const char* kScEn[] = {"Original (default)", "Extra clear"};
					const char* kScDe[] = {"Original (Standard)", "Extra klar"};
					int sc = c.scope >= 2 ? 1 : 0;
					if (combo(tr("Sniper scope"), &sc, sprache.load() == 1 ? kScDe : kScEn, 2)) c.scope = sc ? 2 : 0;
				}
				schalter(tr("Anti-aliasing (FXAA)"), &c.fxaa);
				static const char* kCasEn[] = {"Off", "Sharpen", "Sharpen + upscale"};
				static const char* kCasDe[] = {"Aus", "Schaerfen", "Schaerfen + Skalieren"};
				combo(tr("Sharpening (AMD CAS)"), &c.cas, sprache.load() == 1 ? kCasDe : kCasEn, 3);
				if (c.cas) regler(tr("Sharpening strength"), &c.casSharp, 0, 100);
				static const char* kTvEn[] = {"None", "Scanlines", "Diagonal", "Triangular", "Wave", "CRT (Lottes)"};
				static const char* kTvDe[] = {"Kein Filter", "Scanlines", "Diagonal", "Dreieck", "Welle", "CRT (Lottes)"};
				combo(tr("TV / CRT filter"), &c.tv, sprache.load() == 1 ? kTvDe : kTvEn, 6);
				head(tr("Colour"));
				schalter(tr("Colour adjustment"), &c.shadeboost);
				if (c.shadeboost)
				{
					regler(tr("Brightness"), &c.sbB, 1, 100);
					regler(tr("Contrast"), &c.sbC, 1, 100);
					regler(tr("Saturation"), &c.sbS, 1, 100);
					if (ImGui::Button(tr("Reset colours"))) { c.sbB = c.sbC = c.sbS = 50; }
				}
#ifndef _WIN32
				head(tr("Post effects"));   // the own renderer applies them itself since 13 Dec, vkBasalt is not needed any more
				static const char* kFxEn[] = {"Off", "Original+ (SMAA only)", "Clear (SMAA + sharpen + contrast)", "Cinematic (SMAA + sharpen + colour grade)"};
				static const char* kFxDe[] = {"Aus", "Original+ (nur SMAA)", "Klar (SMAA + Schaerfe + Kontrast)", "Filmisch (SMAA + Schaerfe + Farblook)"};
				combo("##fx", &c.fx, sprache.load() == 1 ? kFxDe : kFxEn, 4);
				ps2xGrauUmbruch(tr("Applies at the next start."));
#endif
			}
			if (s_seite == 3)
			{
				regler(tr("Volume"), &c.volume, 0, 200, "%d %%");
				hilfe(tr("Original sound chip (SPU2) at 48 kHz. Sound is paused while this menu is open."));
				{
					const char* kKlEn[] = {"Off", "Chime", "Retro", "Soft"};
					const char* kKlDe[] = {"Aus", "Glocke", "Retro", "Leise"};
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
					combo(tr("Achievement sound"), &c.erfolgKlang, sprache.load() == 1 ? kKlDe : kKlEn, 4);
					ImGui::SameLine();
					if (ImGui::Button(tr("Play")) && c.erfolgKlang > 0) ps2xklang::erfolg(c.erfolgKlang, c.volume);
					ps2xGrauUmbruch(tr("Plays when you unlock an achievement."));
				}
			}
			if (s_seite == 2)
			{
				head(tr("Gamepad"));
				schalter(tr("Rumble"), &c.rumble);
				if (c.rumble) { ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12); regler(tr("Rumble strength"), &c.rumblePct, 0, 100, "%d %%"); }
				hilfe(tr("Any modern gamepad is detected automatically (Xbox, PlayStation, Switch, Deck)."));
				if (std::strcmp(cfgName(), "ts2-recomp") == 0)
				{ bool fi = c.fadenkreuzImmer != 0; if (schalter(tr("Crosshair always on (classic controls, hip fire)"), &fi)) c.fadenkreuzImmer = fi ? 1 : 0;
				  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Shows the crosshair in the centre also when not aiming. Off = as on the PS2.")); }
				head(tr("Mouse"));
				schalter(tr("Mouse aiming"), &c.maus);
				if (c.maus)
				{
					schalter(tr("Mouse and gamepad together"), &c.mausMitPad);
					if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("The gamepad (right stick, gyro) no longer releases the mouse. Both can aim at the same time."));
					float sens = static_cast<float>(c.mausSens) / 10.f;
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					if (reglerF(tr("Sensitivity"), &sens, 0.1f, 10.f, "%.1f"))
						c.mausSens = std::clamp(static_cast<int>(sens * 10.f + 0.5f), 1, 100);
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
					regler(tr("Zoom sensitivity"), &c.zoomSens, 5, 200, "%d %%");
					schalter(tr("Invert vertical"), &c.mausInvert);
					{ bool aa = c.autoAim != 0; if (schalter(tr("Auto-aim (pulls the aim to enemies, like on the PS2)"), &aa)) c.autoAim = aa ? 1 : 0;
						{ bool rz = c.ruhigZiel != 0; if (schalter(tr("Steady crosshair (no aim sway)"), &rz)) c.ruhigZiel = rz ? 1 : 0;
						  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Off = the original sway while aiming. On: the crosshair stays in the centre and shots go there.")); } }
					(void)c.mausZielmodus;   // mouse aiming always uses the exact aim mode now (ts2_override maus::tick)
					{
						const char* kFkEn[] = {"Cross", "Dot", "Circle", "Off"};
						const char* kFkDe[] = {"Kreuz", "Punkt", "Kreis", "Aus"};
						ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
						combo(tr("Crosshair"), &c.fadenkreuz, sprache.load() == 1 ? kFkDe : kFkEn, 4);
						ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
						regler(tr("Look up/down limit"), &c.nickMax, 40, 85, "%d\xC2\xB0");
					}
					hilfe(tr("Click into the game to capture the mouse, F1 (menu) releases it."));
				}
				if (std::strcmp(cfgName(), "ts2-recomp") == 0)
				{
#if defined(__ANDROID__)
					head(tr("Touch screen"));
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14); regler(tr("Swipe look speed"), &c.touchLook, 20, 300, "%d %%");
					hilfe(tr("Swipe on the right half to look around. Hold R1 and drag to shoot and aim."));
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14); regler(tr("Gyro aiming"), &c.gyro, 0, 300, c.gyro == 0 ? tr("Off") : "%d %%");
					hilfe(tr("Turn the phone to aim. 0 = off. A connected controller always aims with its own stick."));
#endif
					head(tr("Gamepad"));
					bool pm = c.padModern != 0;
					if (schalter(tr("Modern aiming (right stick turns the view, crosshair fixed in the centre)"), &pm)) c.padModern = pm ? 1 : 0;
					hilfe(tr("Off = the original PS2 controls. On: L2 zooms, shots land on the crosshair."));
					if (pm)
					{
						ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14); regler(tr("Turn speed"), &c.padSens, 20, 300, "%d %%");
						// issue #27: the game's auto-aim with modern aiming too (same switch as for the mouse, bridge option 34)
						bool aa = c.autoAim != 0; if (schalter(tr("Auto-aim (pulls the aim to enemies, like on the PS2)"), &aa)) c.autoAim = aa ? 1 : 0;
						{ bool rz = c.ruhigZiel != 0; if (schalter(tr("Steady crosshair (no aim sway)"), &rz)) c.ruhigZiel = rz ? 1 : 0;
						  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Off = the original sway while aiming. On: the crosshair stays in the centre and shots go there.")); }
					}
				}
				head(tr("Key bindings"));
				hilfe(tr("Click a field, then press a key or mouse button. Delete clears, ESC cancels."));
				{
					// take over the result from the window thread
					const int la = lernAktion.load();
					if (la >= 0)
					{
						const int code = lernCode.exchange(0);
						if (code == -1) lernAktion.store(-1);
						else if (code != 0)
						{
							const int pl = lernPlatz.load();
							const int neu = code == 0xffff ? 0 : code; // Entf leert
							if (neu) for (int i = 0; i < kAnzAktionen; ++i) for (int j = 0; j < 2; ++j) if (c.bel[i][j] == neu) c.bel[i][j] = 0; // doppelte entfernen
							c.bel[la][pl] = neu;
							lernAktion.store(-1);
						}
					}
				}
				if (ImGui::BeginTable("belegung", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
				{
					ImGui::TableSetupColumn(tr("Action"), ImGuiTableColumnFlags_WidthStretch, 2.0f);
					ImGui::TableSetupColumn(tr("Primary"), ImGuiTableColumnFlags_WidthStretch, 1.2f);
					ImGui::TableSetupColumn(tr("Secondary"), ImGuiTableColumnFlags_WidthStretch, 1.2f);
					ImGui::TableHeadersRow();
					for (int i = 0; i < kAnzAktionen; ++i)
					{
						ImGui::TableNextRow();
						ImGui::TableNextColumn(); ImGui::TextUnformatted(tr(kAktionen[i].name));
						for (int j = 0; j < 2; ++j)
						{
							ImGui::TableNextColumn();
							const bool lernt = lernAktion.load() == i && lernPlatz.load() == j;
							const std::string t = (lernt ? std::string(tr("... press a key ...")) : tastenName(c.bel[i][j])) + "##b" + std::to_string(i * 2 + j);
							if (ImGui::Button(t.c_str(), ImVec2(-1.f, 0.f)) && !lernt)
							{
								lernCode.store(0); lernPlatz.store(j); lernAb.store(ImGui::GetTime() + 0.25); lernAktion.store(i);
							}
						}
					}
					ImGui::EndTable();
				}
				if (ImGui::Button(tr("Reset to defaults")))
				{
					for (int i = 0; i < kAnzAktionen; ++i) { c.bel[i][0] = kAktionen[i].std1; c.bel[i][1] = kAktionen[i].std2; }
					c.belVersion = kBelegungVersion;
				}
			}
			if (s_opTabWaehlen) s_seite = 6;
			if (onlinePlus() && s_seite == 6)
			{
				s_opTabWaehlen = false;
				head(tr("Play online"));
				if (online::aktiv())
				{
					if (ImGui::Button(tr("Open server browser"))) { s_onlineTabWaehlen = true; Cfg c0 = c; online::aktualisieren(c0.onlineFavs, c0.onlineServer); }
					ImGui::SameLine(); ps2xGrauUmbruch(tr("Join a server, then pick Network Game in the game."));
				}
				else ps2xGrauUmbruch(tr("Online play is not available in this start mode."));
				head(tr("Progress"));
				{
					const int lv = ps2xstats::level(); const long long x = ps2xstats::xp();
					const long long a = ps2xstats::xpFuer(lv), b = ps2xstats::xpFuer(lv + 1);
					ImGui::Text("%s %d", tr("Level"), lv);
					ImGui::ProgressBar(lv >= 50 ? 1.0f : static_cast<float>(x - a) / static_cast<float>(std::max(1LL, b - a)), ImVec2(ImGui::GetFontSize() * 18, 0),
						fmt::format("{} / {} XP", x, lv >= 50 ? x : b).c_str());
					ImGui::Text("%s: %d    %s: %d", tr("Kills"), ps2xstats::kills(), tr("Hits"), ps2xstats::hits());
					hilfe(tr("Hit +10 XP, kill +100 XP. Saved locally; online servers will track it later."));
				}
			}
			if (s_seite == 5)
			{
				static std::vector<std::string> quellen; static double lastScan = -1e9;
				static std::vector<std::string> actCache; static std::string actKey;
				if (ImGui::GetTime() - lastScan > 2.0) { quellen = listSources(); lastScan = ImGui::GetTime(); actKey.clear(); }
				static unsigned linked = 0; static bool dirty = false;
				if (schalter(tr("HD text (own re-typesetting for text pages without a pack)"), &c.hdText)) dirty = true;
				head(tr("Texture packs (PCSX2 format)"));
				if (actKey != c.packs || actKey.empty()) { actCache = activePacks(c.packs); actKey = c.packs.empty() ? std::string("-") : c.packs; }
				const auto& act = actCache;
				if (quellen.empty()) ps2xGrauUmbruch(tr("no packs found"));
				for (const auto& q : quellen)
				{
					bool on = std::find(act.begin(), act.end(), q) != act.end();
					if (schalter(q.c_str(), &on)) { setPackActive(c.packs, q, on); dirty = true; }
				}
				ImGui::TextDisabled(tr("New packs: put the archive into the project's 'texturpakete' folder, %s imports it."), startName());
				{   // 15 Dec 2026: the home folder is shown as ~ (screenshots of the menu get shared; no user name in them)
					std::string q = quellenDir(); const char* hm = std::getenv("HOME"); if (!hm || !*hm) hm = std::getenv("USERPROFILE");
					if (hm && *hm && q.rfind(hm, 0) == 0) q = "~" + q.substr(std::strlen(hm));
					ImGui::TextDisabled(tr("Or extracted to %s/<name>/"), q.c_str());
				}
				if (ImGui::Button(dirty ? tr("Apply and reload textures") : tr("Reload textures")))
				{
					{ std::lock_guard<std::mutex> lk(m); cfg = c; }
					linked = assembleTextures();
					if (g_gs_renderer) { GSTextureReplacements::ReloadReplacementMap(); g_gs_renderer->PurgeTextureCache(true, false, true); }
					dirty = false;
				}
				if (linked) { ImGui::SameLine(); ImGui::TextDisabled(tr("%u files active"), linked); }
				hilfe(tr("Large packs are preloaded into video memory (short pause)."));
			}
			if (s_onlineTabWaehlen) s_seite = 7;
			if (online::aktiv() && s_seite == 7)
			{
				s_onlineTabWaehlen = false;
				static bool einmal = false;
				if (!einmal) { einmal = true; if (online::liste.empty()) online::aktualisieren(c.onlineFavs, c.onlineServer); }
				onlineTab(c, closeReq);
			}
			// Online co-op lobby (story co-op over the online server); PS2XGS_MENU_TAB=koop opens the menu here once (test runs)
			static bool s_koopWaehlen = [] { const char* e = std::getenv("PS2XGS_MENU_TAB"); return e && std::strcmp(e, "koop") == 0; }();
			if (s_koopWaehlen) s_seite = 8;
			if (online::aktiv() && std::strcmp(cfgName(), "ts2-recomp") == 0 && s_seite == 8)
			{
				s_koopWaehlen = false;
				koop::seite();
			}
			// PS2XGS_MENU_TAB=crystalcut (test runs): open the menu on this tab once
			static bool s_ccWaehlen = [] { const char* e = std::getenv("PS2XGS_MENU_TAB"); return e && std::strcmp(e, "crystalcut") == 0; }();
			if (s_ccWaehlen) s_seite = 4;
			if (std::strcmp(cfgName(), "ts2-recomp") == 0 && s_seite == 4)
			{
				s_ccWaehlen = false;
				{ static bool s_gem = false; if (!s_gem) { s_gem = true; Console.WriteLn(fmt::format("[ps2xmenu] Crystal Cut tab: {} restored options, {} profiles", kAnzCc, profile().size())); } }
				head(tr("Presets"));
				hilfe(tr("A preset changes only the settings it is about. Everything can be changed afterwards."));
				static const char* kPre[] = {"Crystal Cut (everything on)", "Original (PS2)", "Steam Deck 60 fps", "Weak PC", "Low stimulus", "1440p performance"};
				for (int i = 0; i < 6; ++i) { if (i) ImGui::SameLine(); if (ImGui::Button(tr(kPre[i]))) preset(c, i); }
				// three groups (6 Dec, user): restored content / game modes / game extensions; each with its own "all" switch
				static const char* kGrKopf[3] = {"Restored content", "Game modes", "Game extensions"};
				static const char* kGrInfo[3] = {"Content cut from the game, found on the disc and brought back. (restart) = takes effect after a restart.",
					"Changes to the game modes and their rules.", "Additions of this port that were never in the game: bigger MapMaker, co-op, comfort."};
				static const char* kGrAlle[3] = {"All restored content", "All game mode changes", "All game extensions"};
				for (int gr = 0; gr < 3; ++gr)
				{
					head(tr(kGrKopf[gr]));
					ps2xGrauUmbruch(tr(kGrInfo[gr]));
					bool alle = true;
					for (int i = 0; i < kAnzCc; ++i) if (kCc[i].gruppe == gr) alle = alle && c.cc[i];
					if (gr == 0) alle = alle && c.fruehStimmen;
					if (gr == 2) alle = alle && c.leichtPlus;
					if (schalter((std::string(tr(kGrAlle[gr])) + "##ccalle" + std::to_string(gr)).c_str(), &alle))
					{
						for (int i = 0; i < kAnzCc; ++i) if (kCc[i].gruppe == gr) c.cc[i] = alle ? 1 : 0;
						if (gr == 0) c.fruehStimmen = alle ? 1 : 0;
						if (gr == 2) c.leichtPlus = alle ? 1 : 0;
					}
					ImGui::Separator();
					if (ImGui::BeginTable((std::string("##cc") + std::to_string(gr)).c_str(), 1, ImGuiTableFlags_SizingStretchProp))   // one column: the switch row, its description below
					{
						for (int i = 0; i < kAnzCc; ++i)
						{
							if (kCc[i].gruppe != gr) continue;
							ImGui::TableNextRow(); ImGui::TableNextColumn();
							bool on = c.cc[i] != 0;
							std::string lab = std::string(tr(kCc[i].name)) + (kCc[i].neustart ? std::string(" ") + tr("(restart)") : std::string()) + "##cc" + std::to_string(i);
							if (schalter(lab.c_str(), &on)) c.cc[i] = on ? 1 : 0;
							ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", tr(kCc[i].info)); ImGui::PopStyleColor();
						}
						if (gr == 0)
						{
							ImGui::TableNextRow(); ImGui::TableNextColumn();
							{ bool fs = c.fruehStimmen != 0; if (schalter(tr("Earlier voice takes (found on the disc)"), &fs)) c.fruehStimmen = fs ? 1 : 0; }
							ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", tr("Louie Bignose uses the voice recorded for him first. Takes effect on the next match.")); ImGui::PopStyleColor();
						}
						if (gr == 2)
						{
							ImGui::TableNextRow(); ImGui::TableNextColumn();
							{ bool lp = c.leichtPlus != 0; if (schalter(tr("Extended Easy Mode (full levels on Easy)"), &lp)) c.leichtPlus = lp ? 1 : 0; }
							ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", tr("Normal and Hard do not change.")); ImGui::PopStyleColor();
							ImGui::TableNextRow(); ImGui::TableNextColumn();
							{ bool mg = c.mmGross != 0; if (schalter(tr("Big MapMaker memory"), &mg)) c.mmGross = mg ? 1 : 0; }
							ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", tr("Four times the MapMaker budget and the extra arcade maps that need it. Off = original memory layout. Restart needed.")); ImGui::PopStyleColor();
							ImGui::TableNextRow(); ImGui::TableNextColumn();
							{ int g = c.mmGegner; ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f); if (regler(tr("MapMaker enemy spawns (0 = original 10)"), &g, 0, 1000)) c.mmGegner = g; }
							ImGui::TableNextColumn(); ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", tr("How many enemy spawn points a MapMaker map may hold.")); ImGui::PopStyleColor();
						}
						ImGui::EndTable();
					}
				}
				head(tr("Profiles"));
				hilfe(tr("A profile keeps every setting (picture, controls, sound, restored content). Load it any time."));
				static char s_name[48] = "";
				static std::string s_meldung;
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.f);
				ImGui::InputTextWithHint("##profilname", tr("Profile name"), s_name, sizeof s_name);
				ImGui::SameLine();
				if (ImGui::Button(tr("Save as profile")))
				{
					const std::string n = profilName(s_name);
					if (!n.empty())
					{
						{ std::lock_guard<std::mutex> lk(m); cfg = c; }
						save();
						std::error_code ec;
						std::filesystem::copy_file(iniPath(), profilDir() + "/" + n + ".ini", std::filesystem::copy_options::overwrite_existing, ec);
						s_meldung = ec ? std::string(tr("Could not save the profile.")) : std::string(tr("Saved: ")) + n;
					}
				}
				for (const std::string& n : profile())
				{
					ImGui::PushID(n.c_str());
					ImGui::BulletText("%s", n.c_str()); ImGui::SameLine();
					if (ImGui::SmallButton(tr("Load")))
					{
						std::error_code ec;
						std::filesystem::copy_file(profilDir() + "/" + n + ".ini", iniPath(), std::filesystem::copy_options::overwrite_existing, ec);
						if (!ec) { load(0.f); { std::lock_guard<std::mutex> lk(m); c = cfg; } s_meldung = std::string(tr("Loaded: ")) + n; }
					}
					ImGui::SameLine();
					if (ImGui::SmallButton(tr("Overwrite")))
					{ { std::lock_guard<std::mutex> lk(m); cfg = c; } save(); std::error_code ec; std::filesystem::copy_file(iniPath(), profilDir() + "/" + n + ".ini", std::filesystem::copy_options::overwrite_existing, ec); s_meldung = std::string(tr("Saved: ")) + n; }
					ImGui::SameLine();
					if (ImGui::SmallButton(tr("Delete"))) { std::error_code ec; std::filesystem::remove(profilDir() + "/" + n + ".ini", ec); s_meldung = std::string(tr("Deleted: ")) + n; }
					ImGui::PopID();
				}
				if (!s_meldung.empty()) ImGui::TextColored(ImVec4(0.50f, 1.00f, 0.42f, 1.0f), "%s", s_meldung.c_str());
			}
			if (s_seite == 9)
			{
				ImGui::TextWrapped("%s", memcardInfo().c_str());
				ps2xGrauUmbruch(tr(speicherHinweis()));
				hilfe(tr("A backup copy of the save data is made at every start."));
				if (std::strcmp(cfgName(), "ts2-recomp") == 0)
				{
					ImGui::Separator();
					bool ua = c.unlockAll != 0;
					if (schalter(tr("Unlock everything (levels, characters, cheats)"), &ua)) c.unlockAll = ua ? 1 : 0;
					ps2xGrauUmbruch(tr("Only while this is on. Your own progress and save data stay untouched."));
					hilfe(tr("Restored content, presets and profiles: Crystal Cut tab."));
					if (!onlinePlus())
					{
						ImGui::Separator();
						bool ch = c.cheatHealth != 0, ca = c.cheatArmor != 0, cm = c.cheatAmmo != 0;
						if (schalter(tr("Infinite health"), &ch)) c.cheatHealth = ch ? 1 : 0;
						if (schalter(tr("Infinite armor"), &ca)) c.cheatArmor = ca ? 1 : 0;
						if (schalter(tr("Infinite ammo"), &cm)) c.cheatAmmo = cm ? 1 : 0;
						hilfe(tr("Cheats for single player and split screen. Off in Online+ and in online matches."));
					}
				}
			}
		}
		ImGui::PopFont();
		ImGui::PopItemWidth();
		ImGui::EndChild();
		// Fusszeile: Buttons unten rechts
		{
			const float bw = ImGui::CalcTextSize(tr("  Back to game  ")).x + ImGui::CalcTextSize(tr("  Quit game  ")).x + ImGui::GetStyle().FramePadding.x * 4 + ImGui::GetStyle().ItemSpacing.x;
			ImGui::SetCursorPos(ImVec2(leisteW + ImGui::GetFontSize() * 2.0f, ImGui::GetWindowHeight() - fussH + ImGui::GetFontSize() * 0.8f));
			{
				const char* kLang[] = {"Auto", "English", "Deutsch"};
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
				int li = c.lang + 1;
				if (ImGui::Combo("##lang", &li, kLang, 3)) c.lang = li - 1;
				ImGui::SameLine(0, ImGui::GetFontSize() * 1.2f);
				ImGui::AlignTextToFramePadding();
				ps2xGrauUmbruch(tr("A select   B back   F1 close   F12 screenshot"));
			}
			ImGui::SameLine(ImGui::GetWindowWidth() - bw - ImGui::GetFontSize() * 1.6f);
			ImGui::PushStyleColor(ImGuiCol_Button, mGelb);
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.82f, 0.48f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.043f, 0.059f, 0.090f, 1.0f));
			if (ImGui::Button(tr("  Back to game  ")))
				closeReq = true;
			ImGui::PopStyleColor(3);
			ImGui::SameLine();
			if (ImGui::Button(tr("  Quit game  ")))
				quitReq = true;
		}
		}
		if (ImGui::IsWindowAppearing())
			ImGui::SetKeyboardFocusHere(-1);
		ImGui::End();
		ImGui::PopStyleVar(5);
		ImGui::PopStyleColor(static_cast<int>(std::size(kFarben)));

		const bool changed = !sameCfg(before, c);
		if (changed)
		{
			{ std::lock_guard<std::mutex> lk(m); cfg = c; }
			if (c.fullscreen != before.fullscreen) fsPending.store(true);
			// Apply only when nothing has changed for ~0.3 s (dragging a slider would otherwise re-apply every frame -> stutter)
			applyAt.store(ImGui::GetTime() + 0.3);
			save();
		}
		if (closeReq) { open.store(false); latch.store(true); }
		if (quitReq) { save(); ps2xhot::aufnahmeBeenden(); std::fflush(nullptr); std::_Exit(0); }
	}

	void toggle()
	{
		const bool o = !open.load();
		open.store(o);
		if (!o) latch.store(true);
	}
}

// ---- ps2x: input directly in the game window (keyboard) + gamepad through SDL3 (also without focus) ----------------
#include <SDL3/SDL.h>
#if !defined(_WIN32) && !defined(__ANDROID__)
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include "ts2_fenster_icon.h"
#include <dlfcn.h>
// Raw mouse input on X11 / XWayland (XInput2 raw motion): unaccelerated counts straight from the device, like raw input
// on Windows. libXi is loaded at run time, so the bridge needs neither its headers nor a link dependency. Without it
// (or with PS2XGS_RAWMOUSE=0) the pointer position is used as before.
namespace ps2xraw
{
	struct XIEventMaskT { int deviceid; int mask_len; unsigned char* mask; };
	struct XIValuatorStateT { int mask_len; unsigned char* mask; double* values; };
	struct XIRawEventT { int type; unsigned long serial; Bool send_event; Display* display; int extension; int evtype; Time time;
		int deviceid; int sourceid; int detail; int flags; XIValuatorStateT valuators; double* raw_values; };
	static int opcode = -1; static bool aktiv = false; static double restX = 0.0, restY = 0.0;
	static bool init(Display* d)
	{
		if (const char* e = std::getenv("PS2XGS_RAWMOUSE"); e && *e == '0') return false;
		int ev = 0, err = 0;
		if (!XQueryExtension(d, "XInputExtension", &opcode, &ev, &err)) return false;
		void* lib = dlopen("libXi.so.6", RTLD_NOW | RTLD_GLOBAL);
		if (!lib) return false;
		auto query = reinterpret_cast<int (*)(Display*, int*, int*)>(dlsym(lib, "XIQueryVersion"));
		auto select = reinterpret_cast<int (*)(Display*, Window, XIEventMaskT*, int)>(dlsym(lib, "XISelectEvents"));
		if (!query || !select) return false;
		int major = 2, minor = 0;
		if (query(d, &major, &minor) != 0) return false;
		unsigned char mask[4] = {0, 0, 0, 0};
		mask[17 >> 3] |= static_cast<unsigned char>(1u << (17 & 7));   // XI_RawMotion
		XIEventMaskT m{1 /* XIAllMasterDevices */, static_cast<int>(sizeof(mask)), mask};
		if (select(d, DefaultRootWindow(d), &m, 1) != 0) return false;
		XFlush(d);
		Console.WriteLn("[ps2x] mouse: raw input (XInput2)");
		return true;
	}
}
#endif
namespace ps2xin
{
	// PS2 button bits (1 = pressed), as in libpad: Select L3 R3 Start Up Right Down Left L2 R2 L1 R1 Tri Circle Cross Square
	enum : u16 { SELECT = 0x0001, L3 = 0x0002, R3 = 0x0004, START = 0x0008, UP = 0x0010, RIGHT = 0x0020, DOWN = 0x0040, LEFT = 0x0080,
		L2 = 0x0100, R2 = 0x0200, L1 = 0x0400, R1 = 0x0800, TRI = 0x1000, CIRCLE = 0x2000, CROSS = 0x4000, SQUARE = 0x8000 };
	std::atomic<u32> keyBtns{0};      // keyboard -> buttons
	std::atomic<int> waffenTaste{0};  // TS2: number key 1-9 pressed (weapon slot), read and cleared by the game (option 39)
	std::atomic<u32> keyStick{0};     // Tastatur -> Sticks: Bits 0-3 links (oben unten links rechts), 4-7 rechts
	std::atomic<u32> padBtns{0};
	std::atomic<u32> padAxes{0x80808080u}; // lx | ly<<8 | rx<<16 | ry<<24
	std::atomic<bool> padOn{false};
	std::atomic<u32> rumble{0}; // lo = kleiner Motor, hi = grosser Motor (0..65535)
	// Mouse aiming: relative movement since the game's last query, only while the mouse is captured
	std::atomic<int> mausDX{0}, mausDY{0};
	std::atomic<bool> mausGefangen{false};
	std::atomic<bool> mausNeu{false};  // first motion event after capturing: only remember the start position
	std::atomic<u32> mausTasten{0};   // (alt, ungenutzt)
	std::atomic<int> mausRad{0};      // (alt, ungenutzt)
	std::atomic<u32> aktivA{0};       // pressed actions (bit = action number), keyboard + mouse
	std::atomic<int> impulse[32] = {}; // Mausrad: anstehende kurze Druecke je Aktion
	// Mouse in the game's own menus (TS2 tells the bridge via ps2xgs_menu_mode when no first-person view is active):
	// the pointer stays free, left click = Cross, right click = Triangle, wheel = D-pad up/down. PS2X_MENUE_MAUS=0 = off.
	std::atomic<bool> menuModus{false};
	std::atomic<long long> menuZeigerMs{-100000};   // last pointer movement over the game window (menu cursor)
	std::atomic<u32> menuBtns{0};
	std::atomic<int> menuRad{0};      // pending wheel notches (+ up, - down)
	// off by default (user test 25 Nov: a click only meant Cross, it never picked the entry under the pointer, and the pointer
	// showed in intros and cutscenes). PS2X_MENUE_MAUS=1 = research.
	bool menuMausAn() { static const bool an = [] { const char* e = std::getenv("PS2X_MENUE_MAUS"); return e && *e == '1'; }(); return an && menuModus.load(); }
	// action pressed/released through keyboard/mouse -> recompute keyBtns/keyStick
	void neuBerechnen()
	{
		const u32 a = aktivA.load();
		u32 b = 0, st = 0;
		for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i)
			if (a & (1u << i))
			{
				const auto& ak = ps2xmenu::kAktionen[i];
				if (ak.wirkung == ps2xmenu::W_TASTE) b |= ak.wert; else if (ak.wirkung == ps2xmenu::W_STICK) st |= ak.wert;
			}
		keyBtns.store(b); keyStick.store(st);
		if (b || st) ps2xosd::tastMs.store(ps2xosd::jetztMs());
	}
	// code (KeySym or kMaus+button) pressed/released; wheel codes create an impulse
	void code(int c, bool down)
	{
		if (c == 0) return;
		int bel[32][2];
		{ std::lock_guard<std::mutex> lk(ps2xmenu::m); std::memcpy(bel, ps2xmenu::cfg.bel, sizeof(bel)); }
		const bool rad = c == ps2xmenu::kMaus + 4 || c == ps2xmenu::kMaus + 5;
		for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i)
			if (bel[i][0] == c || bel[i][1] == c)
			{
				if (rad) { if (down) impulse[i].fetch_add(1); }
				else if (down) aktivA.fetch_or(1u << i); else aktivA.fetch_and(~(1u << i));
			}
		neuBerechnen();
	}
	bool zoomGehalten()
	{
		const u32 a = aktivA.load();
		for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i)
			if ((a & (1u << i)) && ps2xmenu::kAktionen[i].wirkung == ps2xmenu::W_ZOOM) return true;
		return false;
	}
#if !defined(_WIN32) && !defined(__ANDROID__)
	Atom wmDelete = None;
#endif
	bool fullscreen = false;
	SDL_Gamepad* gp = nullptr;
	bool sdlOk = false;
	// ps2x: Spieler 2-4 (weitere Gamepads, Splitscreen). Spieler 1 bleibt gp/padBtns/padAxes (Tastatur + erstes Pad).
	SDL_Gamepad* gpx[3] = {nullptr, nullptr, nullptr};
	std::atomic<u32> xBtns[3] = {0, 0, 0};
	std::atomic<u32> xAxes[3] = {0x80808080u, 0x80808080u, 0x80808080u};
	std::atomic<bool> xOn[3] = {false, false, false};
	// Last input device used: Steam (Deck, desktop mode) sends keyboard/mouse events in addition to the gamepad
	// (D-pad = arrow keys, B = Esc ...). While the gamepad is active, the keyboard does not count as a pad.
	std::atomic<long long> padAktivMs{-100000};
	// Last time the gamepad AIMED (right stick). Only this releases a captured mouse: with Steam Input hybrid layouts
	// (left stick native, right stick as joystick mouse - issue #5) walking with the stick released the mouse after
	// 250 ms and it had to be woken up with a click.
	std::atomic<long long> padZielMs{-100000};
	long long jetztMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
	bool padAktiv() { return jetztMs() - padAktivMs.load() < 1500; }
	// Last real mouse/keyboard input. If the gamepad is used afterwards, the bridge releases the mouse
	// (Steam Deck: a touchscreen tap or the trackpad would otherwise capture the mouse and the game would stay in mouse aiming).
	std::atomic<long long> mausAktivMs{-100000};
	// Which gamepad input releases a captured mouse: on a desktop PC ANY gamepad input (stick, button, trigger), so a player
	// who picks up the controller is never left in the mouse aim mode (user test 25 Nov: stuck in the slow aim walk). On the
	// Steam Deck only aiming with the right stick or gyro, because there the trackpad mouse and the built-in buttons are used
	// together. PS2X_PAD_LOEST_ALT=1 / 0 forces one of the two rules.
	bool padSeitMaus() { static const bool alleEingaben = [] { const char* e = std::getenv("PS2X_PAD_LOEST_ALT"); if (e && *e) return *e == '1'; return !ps2xAufSteamDeck(); }();
		{ std::lock_guard<std::mutex> lk(ps2xmenu::m); if (ps2xmenu::cfg.mausMitPad) return false; }   // option "mouse and gamepad together"
		return (alleEingaben ? padAktivMs.load() : padZielMs.load()) > mausAktivMs.load() + 250; }
	// The mouse was captured when the menu opened: capture it again when the menu closes (issue #5: after a pause the
	// mouse had to be woken up with a click)
	std::atomic<bool> wiederFangen{false};
	// The gamepad released the mouse (user report 11 Dec: a DualSense woke up during a match, the mouse was released and
	// never captured again, aiming went through the desktop pointer). Moving the mouse captures it again once the pad has
	// been idle for a second, no click needed.
	std::atomic<bool> padFrei{false};
	bool mausZurueck() { return padFrei.load() && jetztMs() - padAktivMs.load() > 1000; }

	void key(KeySym ks, bool down)
	{
		int c = static_cast<int>(ks);
		if (c >= 'A' && c <= 'Z') c += 32; // Gross/klein gleich
		code(c, down);
	}

#if !defined(_WIN32) && !defined(__ANDROID__)
	void toggleFullscreen(Display* d, Window w)
	{
		fullscreen = !fullscreen;
		if (s_sdlWin) { SDL_SetWindowFullscreen(s_sdlWin, fullscreen); return; }
		XEvent e{};
		e.xclient.type = ClientMessage;
		e.xclient.window = w;
		e.xclient.message_type = XInternAtom(d, "_NET_WM_STATE", False);
		e.xclient.format = 32;
		e.xclient.data.l[0] = fullscreen ? 1 : 0;
		e.xclient.data.l[1] = static_cast<long>(XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", False));
		e.xclient.data.l[2] = 0;
		e.xclient.data.l[3] = 1;
		XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
		XFlush(d);
	}

#elif defined(__ANDROID__)
	void toggleFullscreen(Display*, Window) { fullscreen = !fullscreen; }   // Android: always full screen
#else
	WINDOWPLACEMENT wpPrev{sizeof(WINDOWPLACEMENT)};
	LONG stylePrev = 0;
	void toggleFullscreen(Display*, Window w)
	{
		fullscreen = !fullscreen;
		if (!w)
			return;
		if (fullscreen)
		{
			stylePrev = GetWindowLongW(w, GWL_STYLE);
			GetWindowPlacement(w, &wpPrev);
			MONITORINFO mi{sizeof(mi)};
			GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
			SetWindowLongW(w, GWL_STYLE, stylePrev & ~WS_OVERLAPPEDWINDOW);
			SetWindowPos(w, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
				mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		}
		else
		{
			SetWindowLongW(w, GWL_STYLE, stylePrev ? stylePrev : WS_OVERLAPPEDWINDOW);
			SetWindowPlacement(w, &wpPrev);
			SetWindowPos(w, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
		}
	}
#endif

	void pollExtraPads();
#if defined(__ANDROID__)
	// Android (4 Dec 2026): no SDL there (NativeActivity, no Java side). The runtime reads the Android gamepad events and hands
	// over the PS2 buttons (same bit layout as above) and the four sticks (lx, ly, rx, ry, 0x80 = centre) via ps2xgs_android_pad.
	std::atomic<u32> androidBtns{0}, androidAxes{0x80808080u};
	std::atomic<bool> androidDa{false};
}
namespace ps2xtouch { std::atomic<long long> s_padMs{0}; }
namespace ps2xin
{
	void pollPad()
	{
		u32 m = androidBtns.load();
		u32 a = androidAxes.load();
		if (m || a != 0x80808080u) { ps2xtouch::s_padMs.store(jetztMs()); mausGefangen.store(false); }   // a real gamepad aims with its own stick
		{ std::lock_guard<std::mutex> lk(ps2xmenu::m); ps2xtouch::s_lookPct.store(ps2xmenu::cfg.touchLook); ps2xtouch::s_gyroPct.store(ps2xmenu::cfg.gyro); }
		const bool touch = ps2xtouch::zustand(m, a);   // touch buttons and sticks on top of the gamepad
		const int lx = static_cast<int>(a & 0xFF) - 128, ly = static_cast<int>((a >> 8) & 0xFF) - 128;
		{
			static bool s_prevToggle = false;   // menu: Select + Start
			const bool tog = (m & SELECT) && (m & START);
			if (tog && !s_prevToggle) ps2xmenu::toggle();
			s_prevToggle = tog;
			if (ps2xmenu::open.load())
			{
				u32 nb = 0;
				if ((m & UP) || ly < -80) nb |= 1;
				if ((m & DOWN) || ly > 80) nb |= 2;
				if ((m & LEFT) || lx < -80) nb |= 4;
				if ((m & RIGHT) || lx > 80) nb |= 8;
				if (m & CROSS) nb |= 16;
				if (m & CIRCLE) nb |= 32;
				static u32 s_prevPadNav = 0;
				const u32 chg = nb ^ s_prevPadNav;
				if (chg) { ps2xmenu::nav.fetch_or(nb & chg); ps2xmenu::nav.fetch_and(~(s_prevPadNav & chg & ~nb)); }
				s_prevPadNav = nb;
				m = 0;
			}
		}
		if (m || a != 0x80808080u) padAktivMs.store(jetztMs());
		padBtns.store(m);
		padAxes.store(a);
		padOn.store(androidDa.load() || touch);
	}
	void pollExtraPads() {}
#else
	// 23 Dec 2026 (code check): seats for the gamepads, seat 0 = player 1. Before, player 1 simply took the first gamepad of the
	// list: when his went to sleep in split screen, player 2's drove both characters, and when it came back it was player 3 and
	// moved nobody until a restart. Now a gamepad that comes back gets its own seat again. Only when nobody was playing with
	// another one (a spare gamepad, the Deck's own buttons) does that one step in for player 1, and it steps back afterwards.
	struct PadPlaetze
	{
		struct Sitz { u32 id = 0; std::string wer; long long benutzt = 0; void* g = nullptr; };   // id 0 = free, benutzt 0 = never
		struct Heim { std::string wer; int sitz; bool weg; u32 id; };
		Sitz s[4];
		std::vector<Heim> heim;
		long long verlorenMs = 0;   // when seat 0 became free
		int freierSitz() const { for (int i = 0; i < 4; ++i) if (!s[i].id) return i; return -1; }
		void umsetzen(int von, int nach) { std::swap(s[von], s[nach]); }
		// da: the connected gamepads in SDL order; auf / zu: open and close one
		template <class Auf, class Zu> void abgleich(const std::vector<std::pair<u32, std::string>>& da, long long jetzt, Auf auf, Zu zu)
		{
			for (int i = 0; i < 4; ++i)
				if (s[i].id && std::none_of(da.begin(), da.end(), [&](const auto& d) { return d.first == s[i].id; }))
				{
					for (Heim& h : heim) if (h.id == s[i].id) h.weg = true;
					zu(s[i].g); s[i] = Sitz{};
					if (i == 0) verlorenMs = jetzt;
				}
			for (const auto& [id, wer] : da)
			{
				if (std::any_of(std::begin(s), std::end(s), [&, i = id](const Sitz& x) { return x.id == i; })) continue;
				Heim* mein = nullptr;
				for (Heim& h : heim) if (h.weg && h.wer == wer && (!mein || (!s[h.sitz].id && s[mein->sitz].id))) mein = &h;
				int ziel = mein ? mein->sitz : freierSitz();
				if (mein && s[ziel].id && std::any_of(heim.begin(), heim.end(), [&](const Heim& h) { return h.id == s[ziel].id && h.sitz == ziel; }))
					ziel = freierSitz();   // another gamepad was taken for this seat on purpose: it stays
				if (ziel < 0) continue;   // more than four
				void* g = auf(id); if (!g) continue;
				if (s[ziel].id)
				{   // somebody stepped in: back to his own seat, or to a free one
					int zurueck = -1; for (const Heim& h : heim) if (h.id == s[ziel].id && !s[h.sitz].id) zurueck = h.sitz;
					if (zurueck < 0) zurueck = freierSitz();
					if (zurueck < 0) { zu(g); continue; }
					umsetzen(ziel, zurueck);
				}
				s[ziel] = Sitz{id, wer, 0, g};
				if (mein) { mein->weg = false; mein->id = id; mein->sitz = ziel; } else heim.push_back({wer, ziel, false, id});
			}
			if (!s[0].id)
				for (int i = 1; i < 4; ++i)
					if (s[i].id && (s[i].benutzt == 0 || verlorenMs - s[i].benutzt > 600000)) { umsetzen(i, 0); break; }
		}
	};
	static PadPlaetze plaetze;
	static std::string padKennung(SDL_JoystickID id)
	{
		char z[64] = {}; SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), z, sizeof(z)); return z;
	}
	static void padSitze()
	{
		std::vector<std::pair<u32, std::string>> da; int n = 0;
		if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) { for (int i = 0; i < n; ++i) da.emplace_back(ids[i], padKennung(ids[i])); SDL_free(ids); }
		SDL_Gamepad* alt[4] = {gp, gpx[0], gpx[1], gpx[2]};
		plaetze.abgleich(da, jetztMs(), [](u32 id) { return static_cast<void*>(SDL_OpenGamepad(id)); }, [](void* g) { SDL_CloseGamepad(static_cast<SDL_Gamepad*>(g)); });
		gp = static_cast<SDL_Gamepad*>(plaetze.s[0].g);
		for (int i = 0; i < 3; ++i) gpx[i] = static_cast<SDL_Gamepad*>(plaetze.s[i + 1].g);
		for (int i = 0; i < 4; ++i)
			if (SDL_Gamepad* g = static_cast<SDL_Gamepad*>(plaetze.s[i].g); g && g != alt[i])
				Console.WriteLn(fmt::format("[ps2x] Gamepad{}: {}", i ? fmt::format(" Spieler {}", i + 1) : std::string(), SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?"));
	}
	void pollPad()
	{
		if (!sdlOk)
		{
			static bool tried = false;
			if (tried)
				return;
			tried = true;
			SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
			sdlOk = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
			if (!sdlOk)
			{
				Console.Error(fmt::format("[ps2x] gamepad support (SDL) not available: {}", SDL_GetError()));
				return;
			}
			int n0 = 0;
			if (SDL_JoystickID* ids0 = SDL_GetJoysticks(&n0)) SDL_free(ids0);
			Console.WriteLn(fmt::format("[ps2x] SDL ready, {} controller(s) found", n0));
		}
		SDL_PumpEvents();
		SDL_UpdateGamepads();
		padSitze();   // seat 0 = gp, seats 1 to 3 = gpx
		if (!gp) { padOn.store(false); padBtns.store(0); padAxes.store(0x80808080u); pollExtraPads(); return; }
		auto btn = [](SDL_GamepadButton b) { return SDL_GetGamepadButton(gp, b); };
		u32 m = 0;
		if (btn(SDL_GAMEPAD_BUTTON_DPAD_UP)) m |= UP;
		if (btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) m |= DOWN;
		if (btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) m |= LEFT;
		if (btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) m |= RIGHT;
		if (btn(SDL_GAMEPAD_BUTTON_SOUTH)) m |= CROSS;
		if (btn(SDL_GAMEPAD_BUTTON_EAST)) m |= CIRCLE;
		if (btn(SDL_GAMEPAD_BUTTON_WEST)) m |= SQUARE;
		if (btn(SDL_GAMEPAD_BUTTON_NORTH)) m |= TRI;
		if (btn(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) m |= L1;
		if (btn(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) m |= R1;
		if (btn(SDL_GAMEPAD_BUTTON_START)) m |= START;
		if (btn(SDL_GAMEPAD_BUTTON_BACK)) m |= SELECT;
		if (btn(SDL_GAMEPAD_BUTTON_LEFT_STICK)) m |= L3;
		if (btn(SDL_GAMEPAD_BUTTON_RIGHT_STICK)) m |= R3;
		if (SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000) m |= L2;
		if (SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000) m |= R2;
		auto ax = [](SDL_GamepadAxis a) -> u32 { const int v = SDL_GetGamepadAxis(gp, a); return static_cast<u32>((v + 32768) >> 8) & 0xFFu; };
		{
			// Menu: Guide button or Select+Start; in the menu the pad drives the navigation
			static bool s_prevToggle = false;
			const bool tog = btn(SDL_GAMEPAD_BUTTON_GUIDE) || (btn(SDL_GAMEPAD_BUTTON_BACK) && btn(SDL_GAMEPAD_BUTTON_START));
			if (tog && !s_prevToggle)
				ps2xmenu::toggle();
			s_prevToggle = tog;
			if (ps2xmenu::open.load())
			{
				const int lx = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY);
				u32 nb = 0;
				if ((m & UP) || ly < -20000) nb |= 1;
				if ((m & DOWN) || ly > 20000) nb |= 2;
				if ((m & LEFT) || lx < -20000) nb |= 4;
				if ((m & RIGHT) || lx > 20000) nb |= 8;
				if (m & CROSS) nb |= 16;
				if (m & CIRCLE) nb |= 32;
				static u32 s_prevPadNav = 0;
				const u32 chg = nb ^ s_prevPadNav;
				if (chg) { ps2xmenu::nav.fetch_or(nb & chg); ps2xmenu::nav.fetch_and(~(s_prevPadNav & chg & ~nb)); }
				s_prevPadNav = nb;
				m = 0;
			}
			// Vibration (from the game through ps2xgs_rumble)
			static u32 s_lastRumble = 0;
			const u32 r = rumble.load();
			bool on; int pct;
			{ std::lock_guard<std::mutex> lk(ps2xmenu::m); on = ps2xmenu::cfg.rumble; pct = ps2xmenu::cfg.rumblePct; }
			const u32 eff = (on && !ps2xmenu::open.load()) ? r : 0u;
			if (eff != s_lastRumble || eff)
			{
				const u16 lo = static_cast<u16>(std::min(65535u, ((eff & 0xFFFFu) * static_cast<u32>(pct)) / 100u));
				const u16 hi = static_cast<u16>(std::min(65535u, ((eff >> 16) * static_cast<u32>(pct)) / 100u));
				SDL_RumbleGamepad(gp, lo, hi, 100);
				s_lastRumble = eff;
			}
		}
		{
			const auto weg = [](SDL_GamepadAxis a) { const int v = SDL_GetGamepadAxis(gp, a); return v > 9000 || v < -9000; };
			if (weg(SDL_GAMEPAD_AXIS_RIGHTX) || weg(SDL_GAMEPAD_AXIS_RIGHTY)) padZielMs.store(jetztMs());
			if (m || weg(SDL_GAMEPAD_AXIS_LEFTX) || weg(SDL_GAMEPAD_AXIS_LEFTY) || weg(SDL_GAMEPAD_AXIS_RIGHTX) || weg(SDL_GAMEPAD_AXIS_RIGHTY) ||
			    btn(SDL_GAMEPAD_BUTTON_GUIDE) || SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000 || SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000)
				{ padAktivMs.store(jetztMs()); plaetze.s[0].benutzt = jetztMs(); }
		}
		padBtns.store(m);
		padAxes.store(ax(SDL_GAMEPAD_AXIS_LEFTX) | (ax(SDL_GAMEPAD_AXIS_LEFTY) << 8) | (ax(SDL_GAMEPAD_AXIS_RIGHTX) << 16) | (ax(SDL_GAMEPAD_AXIS_RIGHTY) << 24));
		padOn.store(true);
		pollExtraPads();
	}

	// ps2x: players 2-4 = seats 1 to 3 (padSitze)
	void pollExtraPads()
	{
		for (int i = 0; i < 3; ++i)
		{
			SDL_Gamepad* g = gpx[i];
			if (!g) { xOn[i].store(false); xBtns[i].store(0); xAxes[i].store(0x80808080u); continue; }
			auto b = [g](SDL_GamepadButton x) { return SDL_GetGamepadButton(g, x); };
			u32 m = 0;
			if (b(SDL_GAMEPAD_BUTTON_DPAD_UP)) m |= UP;
			if (b(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) m |= DOWN;
			if (b(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) m |= LEFT;
			if (b(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) m |= RIGHT;
			if (b(SDL_GAMEPAD_BUTTON_SOUTH)) m |= CROSS;
			if (b(SDL_GAMEPAD_BUTTON_EAST)) m |= CIRCLE;
			if (b(SDL_GAMEPAD_BUTTON_WEST)) m |= SQUARE;
			if (b(SDL_GAMEPAD_BUTTON_NORTH)) m |= TRI;
			if (b(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) m |= L1;
			if (b(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) m |= R1;
			if (b(SDL_GAMEPAD_BUTTON_START)) m |= START;
			if (b(SDL_GAMEPAD_BUTTON_BACK)) m |= SELECT;
			if (b(SDL_GAMEPAD_BUTTON_LEFT_STICK)) m |= L3;
			if (b(SDL_GAMEPAD_BUTTON_RIGHT_STICK)) m |= R3;
			if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000) m |= L2;
			if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000) m |= R2;
			auto a = [g](SDL_GamepadAxis x) -> u32 { const int v = SDL_GetGamepadAxis(g, x); return static_cast<u32>((v + 32768) >> 8) & 0xFFu; };
			if (m) plaetze.s[i + 1].benutzt = jetztMs();
			if (ps2xmenu::open.load()) m = 0;
			xBtns[i].store(m);
			xAxes[i].store(a(SDL_GAMEPAD_AXIS_LEFTX) | (a(SDL_GAMEPAD_AXIS_LEFTY) << 8) | (a(SDL_GAMEPAD_AXIS_RIGHTX) << 16) | (a(SDL_GAMEPAD_AXIS_RIGHTY) << 24));
			xOn[i].store(true);
		}
	}
#endif
}

namespace ps2xmenu
{
	// CPU thread (live playback): apply settings; redraw while the menu is open (game paused)
	void cpuHook()
	{
		ps2xgsq::drain();
		if (applyPending.exchange(false))
		{
			toSettings(s_settings_interface);
			const auto t0 = std::chrono::steady_clock::now();
			VMManager::ApplySettings();
			Console.WriteLn(fmt::format("[ps2xmenu] Einstellungen angewendet ({:.0f} ms)", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()));
		}
		if (fsPending.exchange(false) && ((s_display && s_window != None) || s_sdlWin))
		{
			bool want;
			{ std::lock_guard<std::mutex> lk(m); want = cfg.fullscreen; }
			if (want != ps2xin::fullscreen)
				ps2xin::toggleFullscreen(s_display, s_window);
		}
		{
			// Sound: track the volume, pause in the menu
			static int s_vol = -1;
			static bool s_paused = false;
			int vol;
			{ std::lock_guard<std::mutex> lk(m); vol = cfg.volume; }
			if (vol != s_vol && VMManager::HasValidVM()) { SPU2::SetOutputVolume(static_cast<u32>(vol)); s_vol = vol; }
			const bool o = open.load();
			if (o != s_paused && VMManager::HasValidVM()) { SPU2::SetOutputPaused(o); s_paused = o; }
		}
		if (open.load())
		{
			static auto s_last = std::chrono::steady_clock::now();
			const auto now = std::chrono::steady_clock::now();
			if (now - s_last > std::chrono::milliseconds(16))
			{
				s_last = now;
				MTGS::PresentCurrentFrame();
			}
		}
	}
}

// Keyboard in the game window (X11 and Win32): hotkeys, menu control, otherwise PS2 buttons
static void ps2xKey(KeySym ks, bool down, bool alt)
{
	if (ks == XK_Tab) ps2xfeed::tab.store(down);
	if (down && ps2xin::mausGefangen.load()) ps2xin::mausAktivMs.store(ps2xin::jetztMs());
	if (ps2xmenu::lernAktion.load() >= 0)
	{
		if (down)
		{
			int c = static_cast<int>(ks);
			if (c >= 'A' && c <= 'Z') c += 32;
			ps2xmenu::lernCode.store(ks == XK_Escape ? -1 : c);
		}
		return;
	}
	// Mouse captured = keyboard/mouse is the active device, even with a gamepad lying next to it (stick drift counts as active)
	if (down && ps2xin::padAktiv() && !ps2xin::mausGefangen.load() && !(ks == XK_F7 || ks == XK_F8 || ks == XK_F9 || ks == XK_F10 || ks == XK_F11 || ks == XK_F12 || ks == XK_Print))
	{
		static int s_n = 0;
		if (s_n++ < 3) Console.WriteLn("[ps2x] keyboard event ignored (gamepad active, e.g. Steam desktop layout)");
		return;
	}
		if (down && (ks == XK_F11 || (ks == XK_Return && alt)))
		{
			ps2xin::toggleFullscreen(s_display, s_window);
			std::lock_guard<std::mutex> lk(ps2xmenu::m);
			ps2xmenu::cfg.fullscreen = ps2xin::fullscreen;
		}
		else if (down && [&] {
				// F1 always; the extra menu key is a setting (ESC used to open it, but most players use ESC as "back").
				// ESC always closes an open menu.
				if (ks == XK_F1) return true;
				if (ks == XK_Escape && ps2xmenu::open.load()) return true;
				int mt; { std::lock_guard<std::mutex> lk(ps2xmenu::m); mt = ps2xmenu::cfg.menuTaste; }
				return (mt == 1 && ks == XK_Escape) || (mt == 2 && ks == 0xffbf) || (mt == 3 && ks == 0xffc0) || (mt == 4 && ks == 0xffc1) ||
				       (mt == 5 && (ks == 0x60 || ks == 0x5e || ks == 0xfe52));
			}())
			ps2xmenu::toggle();
		else if ((ks == XK_Escape || ks == XK_BackSpace) && ps2xin::menuModus.load() && !ps2xmenu::open.load())
		{
			// Back in the game's own menus (user request 5 Dec): Esc and Backspace = Triangle while the game shows a menu
			// (the port reports "no first-person view" through ps2xgs_menu_mode). In a level Backspace stays Circle.
			if (down) ps2xin::menuBtns.fetch_or(ps2xin::TRI); else ps2xin::menuBtns.fetch_and(~static_cast<u32>(ps2xin::TRI));
		}
		else if (down && ks == XK_F9)
		{
			bool on;
			{ std::lock_guard<std::mutex> lk(ps2xmenu::m); on = ps2xmenu::cfg.showFps = !ps2xmenu::cfg.showFps; }
			ps2xmenu::applyPending.store(true);
			ps2xmenu::save();
			ps2xhot::toast(on ? "FPS: on" : "FPS: off");
		}
		else if (down && ks == XK_F10)
		{
			const bool on = !ps2xhot::turbo.load();
			ps2xhot::turbo.store(on);
			ps2xhot::toast(on ? "Turbo: on (F10)" : "Turbo: off");
		}
		else if (down && ks == XK_F7)
		{
			const bool on = !ps2xhot::freecam.load();
			ps2xhot::freecam.store(on);
			ps2xhot::toast(on ? "Free camera: on (WASD / Space / Ctrl, Shift = fast, F7 = off)" : "Free camera: off");
		}
		else if (down && ks == XK_F8)
		{
			if (ps2xhot::aufnahme.load()) ps2xhot::aufnahmeStopp();
			else
			{
				char tb[32]; const std::time_t now = std::time(nullptr);
				std::strftime(tb, sizeof(tb), "%Y%m%d_%H%M%S", std::localtime(&now));
				ps2xhot::aufnahmeStart(ps2xhot::shotDir() + "/ts2_" + tb + ".mp4");
			}
		}
		else if (down && (ks == XK_F12 || ks == XK_Print))
		{
			char tb[32]; const std::time_t now = std::time(nullptr);
			std::strftime(tb, sizeof(tb), "%Y%m%d_%H%M%S", std::localtime(&now));
			const std::string p = ps2xhot::shotDir() + "/ts2_" + tb + ".png";
			gsCall([p]() { ps2xShotAspect(); GSQueueSnapshot(p); });
			ps2xhot::toast("Screenshot: " + std::filesystem::path(p).filename().string());   // without the folder: it holds the user name
		}
		else if (ps2xmenu::open.load())
		{
			u32 bit = 0;
			switch (ks)
			{
				case XK_Up: case XK_w: bit = 1; break;
				case XK_Down: case XK_s: bit = 2; break;
				case XK_Left: case XK_a: bit = 4; break;
				case XK_Right: case XK_d: bit = 8; break;
				case XK_Return: case XK_KP_Enter: case XK_space: case XK_x: bit = 16; break;
				case XK_BackSpace: case XK_c: bit = 32; break;
				default: break;
			}
			if (bit) { if (down) ps2xmenu::nav.fetch_or(bit); else ps2xmenu::nav.fetch_and(~bit); }
			if (!down) ps2xin::key(ks, false); // do not leave game keys hanging that were released inside the menu
		}
		else
		{
			// TS2: number keys 1-9 pick a weapon slot (the game override steps through the weapons), unless bound to an action
			if (down && ks >= '1' && ks <= '9' && std::strcmp(ps2xmenu::cfgName(), "ts2-recomp") == 0)
			{
				bool gebunden = false;
				{ std::lock_guard<std::mutex> lk(ps2xmenu::m); for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i) if (ps2xmenu::cfg.bel[i][0] == static_cast<int>(ks) || ps2xmenu::cfg.bel[i][1] == static_cast<int>(ks)) gebunden = true; }
				if (!gebunden) ps2xin::waffenTaste.store(static_cast<int>(ks - '0'));
			}
			// 20 Dec (user, online co-op: "in the game Esc does not open the pause menu, so you cannot end a game"): in a level an
			// unbound Esc works as Start (pause / game menu), like in every PC game. In the game's menus Esc stays "back" (above).
			if (ks == XK_Escape)
			{
				int startTaste = 0; bool gebunden = false;
				{ std::lock_guard<std::mutex> lk(ps2xmenu::m);
				  for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i)
				  { if (ps2xmenu::cfg.bel[i][0] == static_cast<int>(ks) || ps2xmenu::cfg.bel[i][1] == static_cast<int>(ks)) gebunden = true;
				    if (ps2xmenu::kAktionen[i].wert == 0x0008u && !startTaste) startTaste = ps2xmenu::cfg.bel[i][0] > 0 ? ps2xmenu::cfg.bel[i][0] : ps2xmenu::cfg.bel[i][1]; } }
				if (!gebunden && startTaste > 0 && startTaste < ps2xmenu::kMaus) { ps2xin::key(static_cast<KeySym>(startTaste), down); return; }
			}
			ps2xin::key(ks, down);
		}
}

// Mouse button (1 left, 2 middle, 3 right, 4/5 wheel, 8/9 side): capture in learn mode, as a bound action in capture mode
static bool ps2xMausLernen(int knopf, bool down)
{
	if (ps2xmenu::lernAktion.load() < 0) return false;
	if (down && ImGui::GetCurrentContext() && ImGui::GetTime() >= ps2xmenu::lernAb.load())
		ps2xmenu::lernCode.store(ps2xmenu::kMaus + knopf);
	return true;
}
static void ps2xMausTaste(int knopf, bool down)
{
	if (down) ps2xin::mausAktivMs.store(ps2xin::jetztMs());
	ps2xin::code(ps2xmenu::kMaus + knopf, down);
}
static bool ps2xMausWill() // may the mouse be/stay captured?
{
	bool an; { std::lock_guard<std::mutex> lk(ps2xmenu::m); an = ps2xmenu::cfg.maus; }
	return an && !ps2xmenu::open.load() && !ps2xin::menuMausAn() && !(ps2xin::mausGefangen.load() && ps2xin::padSeitMaus());
}

#ifdef _WIN32
static std::thread s_win_thread;
static std::mutex s_win_mtx;
static std::condition_variable s_win_cv;
static bool s_win_ready = false;
static constexpr UINT WM_PS2X_DESTROY = WM_APP + 0x101;

static KeySym ps2xVkToKeySym(WPARAM vk, LPARAM lp)
{
	if (vk >= 'A' && vk <= 'Z')
		return static_cast<KeySym>('a' + (vk - 'A'));
	switch (vk)
	{
		case VK_UP: return XK_Up;
		case VK_DOWN: return XK_Down;
		case VK_LEFT: return XK_Left;
		case VK_RIGHT: return XK_Right;
		case VK_RETURN: return (lp & (1 << 24)) ? XK_KP_Enter : XK_Return;
		case VK_SHIFT: return (MapVirtualKeyW(static_cast<UINT>((lp >> 16) & 0xFF), MAPVK_VSC_TO_VK_EX) == VK_RSHIFT) ? XK_Shift_R : XK_Shift_L;
		case VK_TAB: return XK_Tab;
		case VK_ESCAPE: return XK_Escape;
		case VK_BACK: return XK_BackSpace;
		case VK_SPACE: return XK_space;
		case VK_F1: return XK_F1;
		case VK_F7: return XK_F7;
		case VK_F8: return XK_F8;
		case VK_F9: return XK_F9;
		case VK_F10: return XK_F10;
		case VK_F11: return XK_F11;
		case VK_F12: return XK_F12;
		case VK_SNAPSHOT: return XK_Print;
		case VK_CONTROL: return (lp & (1 << 24)) ? 0xffe4 : 0xffe3;
		case VK_MENU: return 0xffe9;
		case VK_CAPITAL: return 0xffe5;
		case VK_DELETE: return 0xffff;
		case VK_F2: case VK_F3: case VK_F4: case VK_F5: case VK_F6: return static_cast<KeySym>(0xffbe + (vk - VK_F1));
		case VK_HOME: return 0xff50;
		case VK_PRIOR: return 0xff55;
		case VK_NEXT: return 0xff56;
		case VK_END: return 0xff57;
		case VK_INSERT: return 0xff63;
		case VK_NUMPAD0: case VK_NUMPAD1: case VK_NUMPAD2: case VK_NUMPAD3: case VK_NUMPAD4:
		case VK_NUMPAD5: case VK_NUMPAD6: case VK_NUMPAD7: case VK_NUMPAD8: case VK_NUMPAD9:
			return static_cast<KeySym>(0xffb0 + (vk - VK_NUMPAD0)); // XK_KP_0..9
		case VK_ADD: return 0xffab;
		case VK_SUBTRACT: return 0xffad;
		case VK_MULTIPLY: return 0xffaa;
		case VK_DIVIDE: return 0xffaf;
		case VK_DECIMAL: return 0xffae;
		default:
			if (vk >= '0' && vk <= '9') return static_cast<KeySym>(vk);
			// Punctuation, umlauts etc.: the character of the current keyboard layout; in the Latin-1 range the
			// KeySym equals the character code (like XLookupKeysym on X11), above that a Unicode KeySym
			if (const UINT ch = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_CHAR) & 0x7FFFFFFFu; ch >= 0x20)
			{
				if (ch >= 'A' && ch <= 'Z') return static_cast<KeySym>('a' + (ch - 'A'));
				if (ch < 0x100) return static_cast<KeySym>(ch);
				return static_cast<KeySym>(0x01000000u + ch);
			}
			return 0;
	}
}

// 23 Dec 2026 (code check): the gamepad was read from a window timer meant to come every 4 ms. Windows never fires those more often than
// every 10 to 16 ms, and only when no other message waits, so a button press reached the game up to a whole picture late. Now the
// window thread itself looks every 4 ms; the timer stays for the moments when Windows holds the loop (moving or resizing the window).
static void ps2xFensterTakt(HWND hwnd)
{
	ps2xin::pollPad(); // Gamepad ~250 Hz
	if (ps2xin::mausGefangen.load() && !ps2xMausWill()) // menu opened / mouse aiming off -> release
	{
		if (ps2xin::padSeitMaus()) { std::fprintf(stderr, "[maus] released: gamepad in use\n"); ps2xin::padFrei.store(true); }
		ps2xin::wiederFangen.store(ps2xmenu::open.load() && !ps2xin::padSeitMaus());
		ps2xin::mausGefangen.store(false);
		ClipCursor(nullptr);
	}
	else if (!ps2xin::mausGefangen.load() && ps2xin::wiederFangen.load() && !ps2xmenu::open.load())
	{
		ps2xin::wiederFangen.store(false);
		if (GetForegroundWindow() == hwnd && ps2xMausWill())
		{
			RAWINPUTDEVICE rid{0x01, 0x02, 0, hwnd};
			RegisterRawInputDevices(&rid, 1, sizeof(rid));
			RECT cr; GetClientRect(hwnd, &cr); MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&cr), 2);
			ClipCursor(&cr);
			ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
			ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
		}
	}
}

static LRESULT CALLBACK ps2xWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
		case WM_KEYDOWN:
		case WM_SYSKEYDOWN:
		{
			if (lp & (1 << 30)) // ignore auto-repeat while held (like XkbSetDetectableAutoRepeat)
				return 0;
			if (msg == WM_SYSKEYDOWN && wp == VK_F4)
				break;
			if (const KeySym ks = ps2xVkToKeySym(wp, lp))
				ps2xKey(ks, true, msg == WM_SYSKEYDOWN && (lp & (1 << 29)));
			return 0;
		}
		case WM_KEYUP:
		case WM_SYSKEYUP:
			if (const KeySym ks = ps2xVkToKeySym(wp, lp))
				ps2xKey(ks, false, false);
			return 0;
		case WM_SYSCHAR:
			return 0; // no beep on Alt+Enter
		case WM_SYSCOMMAND:
			if ((wp & 0xFFF0) == SC_KEYMENU)
				return 0;
			break;
		case WM_SIZE:
			s_wi.surface_width = LOWORD(lp);
			s_wi.surface_height = HIWORD(lp);
			// ps2x: resize the swap chain - D3D11/Vulkan do not follow the window by themselves (fullscreen left it at the
			// start size, the menu then took the mouse at the wrong place). Only once the CPU thread runs (MTGS open).
			if (LOWORD(lp) > 0 && HIWORD(lp) > 0 && ps2xgsq::aktiv.load())
			{
				ps2xmenu::fensterGroesse();
				const u32 w = LOWORD(lp), h = HIWORD(lp);
				gsCall([w, h]() { if (g_gs_device) GSResizeDisplayWindow(w, h, 1.0f); });
			}
			[[fallthrough]];
		case WM_MOVE:
			if (ps2xin::mausGefangen.load()) // Fenster verschoben / Vollbild gewechselt: Zeigerbegrenzung nachziehen
			{
				RECT cr; GetClientRect(hwnd, &cr); MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&cr), 2);
				ClipCursor(&cr);
			}
			return 0;
		case WM_INPUT:
		{
			if (!ps2xin::mausGefangen.load()) break;
			RAWINPUT ri{}; UINT sz = sizeof(ri);
			if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
				ri.header.dwType == RIM_TYPEMOUSE)
			{
				if (!(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
				{
					ps2xin::mausDX.fetch_add(ri.data.mouse.lLastX);
					ps2xin::mausDY.fetch_add(ri.data.mouse.lLastY);
				}
				else
				{
					// Absolute movement (VM, remote desktop, tablet mode): 0..65535 across the (virtual) screen,
					// build the difference to the last position from it
					static LONG letztX = -1, letztY = -1;
					const bool virt = ri.data.mouse.usFlags & MOUSE_VIRTUAL_DESKTOP;
					const LONG bw = GetSystemMetrics(virt ? SM_CXVIRTUALSCREEN : SM_CXSCREEN);
					const LONG bh = GetSystemMetrics(virt ? SM_CYVIRTUALSCREEN : SM_CYSCREEN);
					const LONG x = static_cast<LONG>(ri.data.mouse.lLastX * static_cast<long long>(bw) / 65535);
					const LONG y = static_cast<LONG>(ri.data.mouse.lLastY * static_cast<long long>(bh) / 65535);
					if (letztX >= 0 && ps2xin::mausGefangen.load())
					{
						ps2xin::mausDX.fetch_add(x - letztX);
						ps2xin::mausDY.fetch_add(y - letztY);
					}
					letztX = x; letztY = y;
				}
			}
			break;
		}
		case WM_MOUSEMOVE:
			ps2xmenu::mouseX.store(GET_X_LPARAM(lp));
			ps2xin::menuZeigerMs.store(ps2xin::jetztMs());
			ps2xmenu::mouseY.store(GET_Y_LPARAM(lp));
			if (!ps2xin::mausGefangen.load() && !ps2xin::menuMausAn() && !ps2xmenu::open.load() && ps2xMausWill() && ps2xin::mausZurueck() && GetForegroundWindow() == hwnd)
			{   // the gamepad had released the mouse: moving it captures it again (see ps2xin::padFrei)
				RAWINPUTDEVICE rid{0x01, 0x02, 0, hwnd};
				RegisterRawInputDevices(&rid, 1, sizeof(rid));
				RECT cr; GetClientRect(hwnd, &cr); MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&cr), 2);
				ClipCursor(&cr);
				ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
				ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
				ps2xin::padFrei.store(false);
				std::fprintf(stderr, "[maus] captured again by moving the mouse\n");
			}
			return 0;
		case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
		{
			const u32 bit = (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) ? 1u : (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) ? 2u : 4u;
			const bool down = (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN);
			const int knopf = bit == 1u ? 1 : bit == 2u ? 3 : 2;
			if (ps2xMausLernen(knopf, down)) return 0;
			if (down) { ps2xmenu::mouseBtn.fetch_or(bit); SetFocus(hwnd); } else ps2xmenu::mouseBtn.fetch_and(~bit);
			if (ps2xin::mausGefangen.load())
				ps2xMausTaste(knopf, down);
			else if (ps2xin::menuMausAn() && !ps2xmenu::open.load() && (bit == 1u || bit == 2u))
			{
				const u32 t = bit == 1u ? ps2xin::CROSS : ps2xin::TRI;
				if (down) ps2xin::menuBtns.fetch_or(t); else ps2xin::menuBtns.fetch_and(~t);
			}
			else if (down && bit == 1u && ps2xMausWill())
			{
				// Fangen: Zeiger aufs Fenster beschraenken, Rohdaten (relative Bewegung) einschalten
				RAWINPUTDEVICE rid{0x01, 0x02, 0, hwnd};
				RegisterRawInputDevices(&rid, 1, sizeof(rid));
				RECT cr; GetClientRect(hwnd, &cr); MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&cr), 2);
				ClipCursor(&cr);
				ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
				ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
			}
			return 0;
		}
		case WM_MOUSEWHEEL:
		{
			const int knopf = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 4 : 5;
			if (ps2xMausLernen(knopf, true)) return 0;
			if (ps2xin::mausGefangen.load()) ps2xMausTaste(knopf, true);
			else if (ps2xin::menuMausAn() && !ps2xmenu::open.load()) ps2xin::menuRad.fetch_add(knopf == 4 ? 1 : -1);
			else ps2xmenu::wheel.fetch_add(knopf == 4 ? 1 : -1);
			return 0;
		}
		case WM_XBUTTONDOWN: case WM_XBUTTONUP:
		{
			const int knopf = GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? 8 : 9;
			const bool down = msg == WM_XBUTTONDOWN;
			if (ps2xMausLernen(knopf, down)) return TRUE;
			if (ps2xin::mausGefangen.load()) ps2xMausTaste(knopf, down);
			return TRUE;
		}
		case WM_KILLFOCUS:
			if (ps2xin::mausGefangen.exchange(false)) ClipCursor(nullptr);
			ps2xin::aktivA.store(0);
			ps2xin::keyBtns.store(0);
			ps2xin::keyStick.store(0);
			return 0;
		case WM_TIMER:
			ps2xFensterTakt(hwnd);
			return 0;
		case WM_SETCURSOR:
			if (LOWORD(lp) == HTCLIENT && !ps2xmenu::open.load()) { SetCursor(nullptr); return TRUE; } // mouse pointer only in the menu
			break;
		case WM_CLOSE:
			ps2xhot::aufnahmeBeenden();
			std::fflush(nullptr);
			std::_Exit(0); // the memory card is written immediately when saving
		case WM_PS2X_DESTROY:
			DestroyWindow(hwnd);
			return 0;
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		default:
			break;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

bool GSRunner::CreatePlatformWindow()
{
	pxAssertRel(!s_window, "Tried to create window when there already was one!");
	if (const char* fs = std::getenv("PS2XGS_FULLSCREEN"); fs && *fs == '1')
		ps2xin::fullscreen = true; // set after showing
	// Win32: messages must run on the thread that created the window -> own UI thread
	s_win_thread = std::thread([] {
		const wchar_t* cls = L"ps2xgs-window";
		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = ps2xWndProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
		wc.lpszClassName = cls;
		wc.hIcon = LoadIcon(GetModuleHandleW(nullptr), MAKEINTRESOURCE(1));
		RegisterClassExW(&wc);
		const char* t = ps2xmenu::envOr("PS2X_WINDOW_TITLE", "TimeSplitters 2 (TS2 Native Recomp)");
		wchar_t titel[256] = {};
		MultiByteToWideChar(CP_UTF8, 0, t, -1, titel, 255);
		RECT r{0, 0, WINDOW_WIDTH, WINDOW_HEIGHT};
		AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
		HWND h = CreateWindowExW(0, cls, titel, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
			nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (h)
		{
			ShowWindow(h, SW_SHOW);
			UpdateWindow(h);
			SetForegroundWindow(h);
			RECT cr{};
			GetClientRect(h, &cr);
			s_wi.type = WindowInfo::Type::Win32;
			s_wi.window_handle = h;
			s_wi.surface_width = static_cast<u32>(cr.right - cr.left);
			s_wi.surface_height = static_cast<u32>(cr.bottom - cr.top);
			s_wi.surface_scale = 1.0f;
			SetTimer(h, 1, 4, nullptr);
		}
		{
			std::lock_guard<std::mutex> lk(s_win_mtx);
			s_window = h;
			s_display = h;
			s_win_ready = true;
		}
		s_win_cv.notify_all();
		if (!h)
			return;
		auto naechster = std::chrono::steady_clock::now();
		for (bool ende = false; !ende;)
		{
			MSG m;
			while (!ende && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
			{
				if (m.message == WM_QUIT) { ende = true; break; }
				TranslateMessage(&m);
				DispatchMessageW(&m);
				if (std::chrono::steady_clock::now() >= naechster) break;   // a fast mouse must not hold up the gamepad
			}
			if (ende) break;
			const auto jetzt = std::chrono::steady_clock::now();
			if (jetzt >= naechster) { if (IsWindow(h)) ps2xFensterTakt(h); naechster = jetzt + std::chrono::milliseconds(4); }
			const auto rest = std::chrono::duration_cast<std::chrono::milliseconds>(naechster - std::chrono::steady_clock::now()).count();
			MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(std::clamp<long long>(rest, 1, 4)), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		}
	});
	{
		std::unique_lock<std::mutex> lk(s_win_mtx);
		s_win_cv.wait(lk, [] { return s_win_ready; });
	}
	if (!s_window)
	{
		Console.Error("Failed to create Win32 window");
		if (s_win_thread.joinable()) s_win_thread.join();
		return false;
	}
	if (ps2xin::fullscreen) { ps2xin::fullscreen = false; ps2xin::toggleFullscreen(s_display, s_window); }
	return true;
}

void GSRunner::DestroyPlatformWindow()
{
	if (s_window)
	{
		PostMessageW(s_window, WM_PS2X_DESTROY, 0, 0);
		if (s_win_thread.joinable()) s_win_thread.join();
		s_window = None;
		s_display = nullptr;
	}
}

std::optional<WindowInfo> GSRunner::GetPlatformWindowInfo()
{
	WindowInfo wi;
	if (s_window)
		wi = s_wi;
	else
		wi.type = WindowInfo::Type::Surfaceless;
	return wi;
}

void GSRunner::PumpPlatformMessages(bool forever)
{
	// The messages run in the window's UI thread; without a window (test run) only poll the gamepads here
	do
	{
		if (s_shutdown_requested.load())
			return;
		if (forever)
		{
			if (!s_window)
				ps2xin::pollPad();
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	} while (forever && !s_shutdown_requested.load());
}

void GSRunner::StopPlatformMessagePump()
{
	s_shutdown_requested.store(true);
}
#elif defined(__ANDROID__)
// Android: the runtime hands over its NativeActivity window (ps2xgs_android_window) before ps2xgs_start
static std::atomic<ANativeWindow*> s_androidFenster{nullptr};
static std::atomic<int> s_androidB{0}, s_androidH{0};
bool GSRunner::CreatePlatformWindow()
{
	for (int i = 0; i < 500 && !s_androidFenster.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
	s_window = s_androidFenster.load();
	if (!s_window) { Console.Error("[ps2x] Android: no window from the runtime"); return false; }
	s_display = s_window;
	s_wi.type = WindowInfo::Type::Android;
	s_wi.window_handle = s_window;
	s_wi.surface_width = static_cast<u32>(s_androidB.load() > 0 ? s_androidB.load() : ANativeWindow_getWidth(s_window));
	s_wi.surface_height = static_cast<u32>(s_androidH.load() > 0 ? s_androidH.load() : ANativeWindow_getHeight(s_window));
	s_wi.surface_scale = 1.0f;
	Console.WriteLn(fmt::format("[ps2x] Android window {}x{}", s_wi.surface_width, s_wi.surface_height));
	return true;
}

void GSRunner::DestroyPlatformWindow()
{
	s_display = nullptr;
	s_window = None;
}

std::optional<WindowInfo> GSRunner::GetPlatformWindowInfo()
{
	WindowInfo wi;
	if (s_window)
		wi = s_wi;
	else
		wi.type = WindowInfo::Type::Surfaceless;
	return wi;
}

void GSRunner::PumpPlatformMessages(bool forever)
{
	// the runtime's activity loop reads the Android events; here only the pads (handed over by the runtime)
	do
	{
		ps2xin::pollPad();
		if (forever) std::this_thread::sleep_for(std::chrono::milliseconds(4));
	} while (forever && !s_shutdown_requested.load());
}
void ps2xAndroidFenster(void* window, int w, int h) { s_androidB.store(w); s_androidH.store(h); s_androidFenster.store(static_cast<ANativeWindow*>(window)); }
void GSRunner::StopPlatformMessagePump()
{
	s_shutdown_requested.store(true);
}
#if defined(PS2X_ARMSX2)
// ARMSX2's PCSX2 expects these from its Java/JNI host (main.cpp). The TS2 runtime has no Java side: the resources lie in the
// app's files folder already, content:// URIs are not used, vibration goes through the runtime later.
void Host::Internal::EnsureAndroidResourceSubdirCopied(const char*) {}
bool Host::ConfirmMessage(const std::string_view, const std::string_view) { return true; }
int FileSystem::OpenFDFileContent(const char*) { return -1; }
void AndroidUpdatePadVibration(u32, float, float) {}
#endif
#else
// ---------------------------------------------------------------------------------------------------------------------
// Native Wayland window (17 Dec 2026), see s_sdlWin. Same input paths as the X11 window below: keys go through ps2xKey with
// X keysyms, buttons through the same capture / menu logic, captured mouse movement as unaccelerated relative counts.
static bool ps2xSdlGewuenscht()
{
	if (const char* e = std::getenv("PS2XGS_X11"); e && *e == '1') return false;
	if (const char* e = std::getenv("PS2X_HIDE_WINDOW"); e && *e == '1') return false;   // hidden test windows: X11
	if (const char* e = std::getenv("PS2XGS_WAYLAND"); e && *e == '1') { const char* wd = std::getenv("WAYLAND_DISPLAY"); return wd && *wd; }
	// Steam Deck / gamescope: stays on the tested X11 window (gamescope scales itself, no mixed monitor scales there)
	if (std::getenv("GAMESCOPE_WAYLAND_DISPLAY") || std::getenv("SteamDeck") || ps2xAufSteamDeck()) return false;
	const char* wd = std::getenv("WAYLAND_DISPLAY");
	return wd && *wd;
}
static unsigned long ps2xSdlKeySym(SDL_Keycode k)
{
	if (k >= 0x20 && k < 0x7f) return static_cast<unsigned long>(k);   // printable: X keysym = character (unshifted, like XLookupKeysym(.., 0))
	switch (k)
	{
		case SDLK_RETURN: return 0xff0d; case SDLK_ESCAPE: return 0xff1b; case SDLK_BACKSPACE: return 0xff08; case SDLK_TAB: return 0xff09;
		case SDLK_DELETE: return 0xffff; case SDLK_INSERT: return 0xff63; case SDLK_HOME: return 0xff50; case SDLK_END: return 0xff57;
		case SDLK_PAGEUP: return 0xff55; case SDLK_PAGEDOWN: return 0xff56; case SDLK_LEFT: return 0xff51; case SDLK_UP: return 0xff52;
		case SDLK_RIGHT: return 0xff53; case SDLK_DOWN: return 0xff54; case SDLK_LSHIFT: return 0xffe1; case SDLK_RSHIFT: return 0xffe2;
		case SDLK_LCTRL: return 0xffe3; case SDLK_RCTRL: return 0xffe4; case SDLK_CAPSLOCK: return 0xffe5; case SDLK_LALT: return 0xffe9;
		case SDLK_RALT: return 0xffea; case SDLK_LGUI: return 0xffeb; case SDLK_RGUI: return 0xffec; case SDLK_PAUSE: return 0xff13;
		case SDLK_KP_ENTER: return 0xff8d; case SDLK_KP_PLUS: return 0xffab; case SDLK_KP_MINUS: return 0xffad; case SDLK_KP_MULTIPLY: return 0xffaa;
		case SDLK_KP_DIVIDE: return 0xffaf; case SDLK_KP_PERIOD: return 0xffae;
		default: break;
	}
	if (k >= SDLK_F1 && k <= SDLK_F12) return 0xffbe + static_cast<unsigned long>(k - SDLK_F1);
	if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return 0xffb1 + static_cast<unsigned long>(k - SDLK_KP_1);
	if (k == SDLK_KP_0) return 0xffb0;
	return 0;
}
static bool ps2xSdlFangen()
{
	if (!s_sdlWin || SDL_GetKeyboardFocus() != s_sdlWin) return false;
	if (!SDL_SetWindowRelativeMouseMode(s_sdlWin, true)) return false;
	ps2xin::mausNeu.store(true);
	ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
	ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
	return true;
}
static void ps2xSdlLoslassen() { if (s_sdlWin) SDL_SetWindowRelativeMouseMode(s_sdlWin, false); }
// the monitor the game opens on: the one under the mouse pointer, or PS2XGS_MONITOR (part of the name, or "widest")
static SDL_DisplayID ps2xSdlMonitor()
{
	SDL_DisplayID d = SDL_GetPrimaryDisplay();
	// 17 Dec 2026: the monitor under the mouse only where the mouse position is known before a window exists (X11). On Wayland
	// it is not (0,0 = whatever monitor sits top left: a player's game opened on his portrait side monitor), so the primary one.
	const char* drv = SDL_GetCurrentVideoDriver();
	if (!(drv && std::strcmp(drv, "wayland") == 0))
	{ float mx = 0.f, my = 0.f; SDL_GetGlobalMouseState(&mx, &my); SDL_Point pt{static_cast<int>(mx), static_cast<int>(my)}; if (SDL_DisplayID dm = SDL_GetDisplayForPoint(&pt)) d = dm; }
	if (const char* want = std::getenv("PS2XGS_MONITOR"); want && *want)
	{
		int n = 0;
		if (SDL_DisplayID* ids = SDL_GetDisplays(&n))
		{
			int best = 0;
			for (int i = 0; i < n; ++i)
			{
				const char* nm = SDL_GetDisplayName(ids[i]); const SDL_DisplayMode* dm = SDL_GetDesktopDisplayMode(ids[i]);
				if (std::strcmp(want, "widest") == 0) { if (dm && dm->w > best) { best = dm->w; d = ids[i]; } }
				else if (nm && std::strstr(nm, want)) { d = ids[i]; break; }
			}
			SDL_free(ids);
		}
	}
	return d;
}
static int ps2xSdlMonitorPixelHoehe(SDL_DisplayID d)
{
	const SDL_DisplayMode* dm = SDL_GetDesktopDisplayMode(d);
	return dm ? static_cast<int>(std::lround(dm->h * (dm->pixel_density > 0.f ? dm->pixel_density : 1.f))) : 0;
}
// 17 Dec 2026: the own renderer asks for the monitor height (its "Auto" resolution) before the window exists: then the
// monitor is looked up once with a short-lived SDL video connection (closed again; the window thread opens its own).
static int ps2xMonitorHoehe()
{
	if (const int h = ps2xext::monitorH.load()) return h;
	if (!ps2xSdlGewuenscht()) return 0;
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland");
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return 0;
	const int h = ps2xSdlMonitorPixelHoehe(ps2xSdlMonitor());
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
	std::fprintf(stderr, "[ps2x] monitor looked up before the window: %d pixels high\n", h);
	return h;
}
static bool ps2xSdlFenster()
{
	SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland");
	SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");   // raw counts, like XInput2 raw motion
	SDL_SetHint(SDL_HINT_APP_ID, ps2xmenu::cfgName());
	if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) { std::fprintf(stderr, "[ps2x] Wayland window not available (%s), using X11\n", SDL_GetError()); return false; }
	// Window size in logical units: the configured size was meant in pixels; never larger than 85 % of the usable area.
	const SDL_DisplayID d = ps2xSdlMonitor();
	{   // all monitors in the log
		int n = 0;
		if (SDL_DisplayID* ids = SDL_GetDisplays(&n))
		{
			for (int i = 0; i < n; ++i) { const char* nm = SDL_GetDisplayName(ids[i]); const SDL_DisplayMode* dm = SDL_GetDesktopDisplayMode(ids[i]);
				std::fprintf(stderr, "[ps2x] monitor %d: %s, %dx%d (logical), %d pixels high%s\n", i, nm ? nm : "?", dm ? dm->w : 0, dm ? dm->h : 0, ps2xSdlMonitorPixelHoehe(ids[i]), ids[i] == d ? " <- game" : ""); }
			SDL_free(ids);
		}
	}
	const float sc = std::max(1.0f, SDL_GetDisplayContentScale(d));
	int w = static_cast<int>(ps2xFensterMass(false) / sc), h = static_cast<int>(ps2xFensterMass(true) / sc);
	SDL_Rect ub{}; if (SDL_GetDisplayUsableBounds(d, &ub) && ub.w > 0 && ub.h > 0)
	{ const float f = std::min({1.0f, ub.w * 0.85f / w, ub.h * 0.85f / h}); w = static_cast<int>(w * f); h = static_cast<int>(h * f); }
	// the window (and its fullscreen) on the chosen monitor: on Wayland SDL passes this display as the fullscreen output
	const SDL_PropertiesID cp = SDL_CreateProperties();
	SDL_SetStringProperty(cp, SDL_PROP_WINDOW_CREATE_TITLE_STRING, ps2xmenu::envOr("PS2X_WINDOW_TITLE", "TimeSplitters 2 (TS2 Native Recomp)"));
	SDL_SetNumberProperty(cp, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(d));
	SDL_SetNumberProperty(cp, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(d));
	SDL_SetNumberProperty(cp, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
	SDL_SetNumberProperty(cp, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
	SDL_SetBooleanProperty(cp, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
	SDL_SetBooleanProperty(cp, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
	SDL_Window* win = SDL_CreateWindowWithProperties(cp);
	SDL_DestroyProperties(cp);
	if (!win) { std::fprintf(stderr, "[ps2x] Wayland window failed (%s), using X11\n", SDL_GetError()); SDL_QuitSubSystem(SDL_INIT_VIDEO); return false; }
	const SDL_PropertiesID pr = SDL_GetWindowProperties(win);
	void* wd = SDL_GetPointerProperty(pr, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
	void* ws = SDL_GetPointerProperty(pr, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
	if (!wd || !ws) { SDL_DestroyWindow(win); SDL_QuitSubSystem(SDL_INIT_VIDEO); std::fprintf(stderr, "[ps2x] no Wayland surface, using X11\n"); return false; }
	{   // window icon (ARGB like _NET_WM_ICON)
		if (SDL_Surface* ic = SDL_CreateSurface(static_cast<int>(kTs2IconW), static_cast<int>(kTs2IconH), SDL_PIXELFORMAT_ARGB8888))
		{
			for (unsigned i = 0; i < kTs2IconW * kTs2IconH; ++i) static_cast<u32*>(ic->pixels)[(i / kTs2IconW) * (ic->pitch / 4) + i % kTs2IconW] = static_cast<u32>(kTs2Icon[i]);
			SDL_SetWindowIcon(win, ic); SDL_DestroySurface(ic);
		}
	}
	s_sdlWin = win;
	ps2xext::monitorH.store(ps2xSdlMonitorPixelHoehe(d));
	int pw = 0, ph = 0; SDL_GetWindowSizeInPixels(win, &pw, &ph);
	s_wi.type = WindowInfo::Type::Wayland;
	s_wi.display_connection = wd;
	s_wi.window_handle = ws;
	s_wi.surface_width = static_cast<u32>(pw);
	s_wi.surface_height = static_cast<u32>(ph);
	s_wi.surface_scale = SDL_GetWindowDisplayScale(win);
	std::fprintf(stderr, "[ps2x] native Wayland window: %dx%d pixels (scale %.2f, monitor %s, %d pixels high)\n", pw, ph, s_wi.surface_scale, SDL_GetDisplayName(d) ? SDL_GetDisplayName(d) : "?", ps2xext::monitorH.load());
	if (const char* fs = std::getenv("PS2XGS_FULLSCREEN"); fs && *fs == '1') { ps2xin::fullscreen = false; ps2xin::toggleFullscreen(nullptr, None); }
	SDL_ShowWindow(win); SDL_RaiseWindow(win);
	return true;
}
static void ps2xSdlPump(bool forever)
{
	do
	{
		SDL_Event ev;
		while (SDL_PollEvent(&ev))
		{
			switch (ev.type)
			{
				case SDL_EVENT_QUIT:
				case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
					Console.WriteLn("[ps2x] window closed -> quitting the game");
					std::fflush(nullptr);
					std::_Exit(0);
				case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
					if (ev.window.data1 > 0 && ev.window.data2 > 0)
					{
						s_wi.surface_width = static_cast<u32>(ev.window.data1); s_wi.surface_height = static_cast<u32>(ev.window.data2);
						s_wi.surface_scale = SDL_GetWindowDisplayScale(s_sdlWin);
						ps2xmenu::fensterGroesse();
						std::fprintf(stderr, "[ps2x] window now %dx%d pixels\n", ev.window.data1, ev.window.data2);
					}
					break;
				case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: ps2xin::fullscreen = true; break;
				case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: ps2xin::fullscreen = false; break;
				case SDL_EVENT_WINDOW_FOCUS_LOST:
					if (ps2xin::mausGefangen.exchange(false)) ps2xSdlLoslassen();
					ps2xin::aktivA.store(0); ps2xin::keyBtns.store(0); ps2xin::keyStick.store(0);
					break;
				case SDL_EVENT_KEY_DOWN:
				case SDL_EVENT_KEY_UP:
				{
					if (ev.key.repeat) break;
					const unsigned long ks = ps2xSdlKeySym(ev.key.key);
					if (!ks) break;
					const bool down = ev.type == SDL_EVENT_KEY_DOWN;
					if (down) { static int s_keys = 0; if (s_keys++ == 0) Console.WriteLn("[ps2x] keyboard active"); if (std::getenv("PS2X_KEYLOG")) std::fprintf(stderr, "[ps2x] key %lx\n", ks); }
					ps2xKey(static_cast<KeySym>(ks), down, (ev.key.mod & SDL_KMOD_ALT) != 0);
					break;
				}
				case SDL_EVENT_MOUSE_MOTION:
				{
					const float dpr = SDL_GetWindowPixelDensity(s_sdlWin);
					ps2xmenu::mouseX.store(static_cast<int>(ev.motion.x * dpr));
					ps2xmenu::mouseY.store(static_cast<int>(ev.motion.y * dpr));
					ps2xin::menuZeigerMs.store(ps2xin::jetztMs());
					if (!ps2xin::mausGefangen.load() && !ps2xin::menuMausAn() && ps2xMausWill() && !ps2xmenu::open.load() &&
					    (ps2xAufSteamDeck() ? !ps2xin::padSeitMaus() : ps2xin::mausZurueck()))
					{
						if (ps2xSdlFangen() && ps2xin::padFrei.exchange(false)) std::fprintf(stderr, "[maus] captured again by moving the mouse\n");
					}
					else if (ps2xin::mausGefangen.load())
					{
						static double rx = 0.0, ry = 0.0;
						if (ps2xin::mausNeu.exchange(false)) { rx = ry = 0.0; break; }
						rx += ev.motion.xrel; ry += ev.motion.yrel;
						const int ix = static_cast<int>(rx), iy = static_cast<int>(ry); rx -= ix; ry -= iy;
						if (ix) ps2xin::mausDX.fetch_add(ix);
						if (iy) ps2xin::mausDY.fetch_add(iy);
					}
					break;
				}
				case SDL_EVENT_MOUSE_BUTTON_DOWN:
				case SDL_EVENT_MOUSE_BUTTON_UP:
				{
					// SDL: 1 left, 2 middle, 3 right, 4/5 side buttons -> X numbering 1/2/3 and 8/9
					unsigned b = ev.button.button; if (b == 4) b = 8; else if (b == 5) b = 9;
					const bool down = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
					if (ps2xMausLernen(static_cast<int>(b), down)) break;
					if (b == 8 || b == 9) { if (ps2xin::mausGefangen.load()) ps2xMausTaste(static_cast<int>(b), down); break; }
					if (b >= 1 && b <= 3)
					{
						const u32 bit = (b == 1) ? 1u : (b == 3) ? 2u : 4u;
						if (down) ps2xmenu::mouseBtn.fetch_or(bit); else ps2xmenu::mouseBtn.fetch_and(~bit);
						if (ps2xin::mausGefangen.load()) ps2xMausTaste(static_cast<int>(b), down);
						else if (ps2xin::menuMausAn() && !ps2xmenu::open.load() && (b == 1 || b == 3))
						{
							const u32 t = b == 1 ? ps2xin::CROSS : ps2xin::TRI;
							if (down) ps2xin::menuBtns.fetch_or(t); else ps2xin::menuBtns.fetch_and(~t);
						}
						else if (down && b == 1 && ps2xMausWill()) ps2xSdlFangen();
					}
					break;
				}
				case SDL_EVENT_MOUSE_WHEEL:
				{
					const int n = ev.wheel.integer_y; if (!n) break;
					const unsigned b = n > 0 ? 4u : 5u;
					for (int i = 0; i < std::abs(n); ++i)
					{
						if (ps2xin::mausGefangen.load()) ps2xMausTaste(static_cast<int>(b), true);
						else if (ps2xin::menuMausAn() && !ps2xmenu::open.load()) ps2xin::menuRad.fetch_add(b == 4 ? 1 : -1);
						else ps2xmenu::wheel.fetch_add(b == 4 ? 1 : -1);
					}
					break;
				}
				default: break;
			}
		}
		if (s_shutdown_requested.load()) return;
		if (forever)
		{
			static int s_cursorAus = -1;
			const int aus = ps2xmenu::open.load() ? 0 : 1;
			if (aus != s_cursorAus) { if (aus) SDL_HideCursor(); else SDL_ShowCursor(); s_cursorAus = aus; }
			if (ps2xin::mausGefangen.load() && !ps2xMausWill())
			{
				if (ps2xin::padSeitMaus()) { std::fprintf(stderr, "[maus] released: gamepad in use\n"); ps2xin::padFrei.store(true); }
				ps2xin::wiederFangen.store(ps2xmenu::open.load() && !ps2xin::padSeitMaus());
				ps2xin::mausGefangen.store(false);
				for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i) ps2xin::impulse[i].store(0);
				ps2xSdlLoslassen();
			}
			else if (!ps2xin::mausGefangen.load() && ps2xin::wiederFangen.load() && !ps2xmenu::open.load())
			{
				ps2xin::wiederFangen.store(false);
				if (ps2xMausWill()) ps2xSdlFangen();
			}
			static u32 s_tick = 0;
			if ((++s_tick & 3u) == 0u) ps2xin::pollPad();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	} while (forever && !s_shutdown_requested.load());
}
bool GSRunner::CreatePlatformWindow()
{
	pxAssertRel(!s_display && s_window == None, "Tried to create window when there already was one!");
	if (!s_sdlWin && ps2xSdlGewuenscht() && ps2xSdlFenster()) return true;

	XInitThreads();
	s_display = XOpenDisplay(nullptr);
	if (!s_display)
	{
		Console.Error("Failed to open X11 display");
		return false;
	}

	int screen = DefaultScreen(s_display);
	Window root = RootWindow(s_display, screen);

	s_window = XCreateSimpleWindow(s_display, root, 0, 0, ps2xFensterMass(false), ps2xFensterMass(true), 1,
		BlackPixel(s_display, screen), WhitePixel(s_display, screen));

	if (s_window == None)
	{
		Console.Error("Failed to create X11 window");
		XCloseDisplay(s_display);
		s_display = nullptr;
		return false;
	}

	XStoreName(s_display, s_window, ps2xmenu::envOr("PS2X_WINDOW_TITLE", "TimeSplitters 2 (TS2 Native Recomp)"));
	XSelectInput(s_display, s_window, StructureNotifyMask | KeyPressMask | KeyReleaseMask | FocusChangeMask |
		ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
	XkbSetDetectableAutoRepeat(s_display, True, nullptr); // held keys without release/press flicker
	ps2xin::wmDelete = XInternAtom(s_display, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(s_display, s_window, &ps2xin::wmDelete, 1);
	{
		XClassHint* ch = XAllocClassHint();
		if (ch) { ch->res_name = const_cast<char*>(ps2xmenu::cfgName()); ch->res_class = const_cast<char*>(ps2xmenu::cfgName()); XSetClassHint(s_display, s_window, ch); XFree(ch); }
	}
	if (const char* fs = std::getenv("PS2XGS_FULLSCREEN"); fs && *fs == '1')
		ps2xin::fullscreen = true; // set after showing
	{
		// Without WM_HINTS input=True some window managers (KWin under XWayland) do not give the window keyboard focus
		if (XWMHints* wh = XAllocWMHints())
		{
			wh->flags = InputHint | StateHint;
			wh->input = True;
			wh->initial_state = NormalState;
			XSetWMHints(s_display, s_window, wh);
			XFree(wh);
		}
	}
	{
		// Window icon (user test 18 Nov: KDE showed the generic X icon, which looked like the game ran through Wine).
		// _NET_WM_ICON = width, height, ARGB pixels as longs.
		std::vector<unsigned long> ic; ic.reserve(2 + kTs2IconW * kTs2IconH);
		ic.push_back(kTs2IconW); ic.push_back(kTs2IconH);
		for (unsigned i = 0; i < kTs2IconW * kTs2IconH; ++i) ic.push_back(kTs2Icon[i]);
		XChangeProperty(s_display, s_window, XInternAtom(s_display, "_NET_WM_ICON", False), XA_CARDINAL, 32, PropModeReplace,
			reinterpret_cast<const unsigned char*>(ic.data()), static_cast<int>(ic.size()));
		// Monitor (user test 18 Nov: with three monitors the game opened on a different one every time, once on the
		// portrait one, 1440x2560, where fullscreen stretched the picture and the text). The window now opens centred on
		// the monitor under the mouse pointer, i.e. where the player clicked the launcher. USPosition so KWin keeps it.
		// PS2XGS_NO_PLACE=1 = old behaviour (window manager decides).
		if (!(std::getenv("PS2XGS_NO_PLACE") && *std::getenv("PS2XGS_NO_PLACE") == '1'))
		{
			Window rr, cr; int px = 0, py = 0, wx, wy; unsigned mask;
			if (XQueryPointer(s_display, root, &rr, &cr, &px, &py, &wx, &wy, &mask))
			{
				int mx = 0, my = 0, mw = DisplayWidth(s_display, screen), mh = DisplayHeight(s_display, screen);
				int n = 0;
				if (XRRMonitorInfo* mon = XRRGetMonitors(s_display, root, True, &n))
				{
					for (int i = 0; i < n; ++i)
						if (px >= mon[i].x && px < mon[i].x + mon[i].width && py >= mon[i].y && py < mon[i].y + mon[i].height)
						{ mx = mon[i].x; my = mon[i].y; mw = mon[i].width; mh = mon[i].height; break; }
					XRRFreeMonitors(mon);
				}
				const int w = static_cast<int>(ps2xFensterMass(false)), h = static_cast<int>(ps2xFensterMass(true));
				const int x = mx + std::max(0, (mw - w) / 2), y = my + std::max(0, (mh - h) / 2);
				XMoveWindow(s_display, s_window, x, y);
				if (XSizeHints* sh = XAllocSizeHints()) { sh->flags = USPosition | PPosition; sh->x = x; sh->y = y; XSetWMNormalHints(s_display, s_window, sh); XFree(sh); }
				Console.WriteLn("(ps2xgs) window placed on the monitor at %d,%d (%dx%d)", mx, my, mw, mh);
				std::fprintf(stderr, "[ps2x] X11 window on the monitor at %d,%d (%dx%d X pixels)\n", mx, my, mw, mh);
				ps2xext::monitorH.store(mh);
			}
		}
	}
	XMapRaised(s_display, s_window);

	s_wi.type = WindowInfo::Type::X11;
	s_wi.display_connection = s_display;
	s_wi.window_handle = reinterpret_cast<void*>(s_window);
	s_wi.surface_width = ps2xFensterMass(false);
	s_wi.surface_height = ps2xFensterMass(true);
	s_wi.surface_scale = 1.0f;

	XFlush(s_display);
	PumpPlatformMessages();
	if (ps2xin::fullscreen) { ps2xin::fullscreen = false; ps2xin::toggleFullscreen(s_display, s_window); }
	return true;
}

void GSRunner::DestroyPlatformWindow()
{
	if (s_sdlWin) { SDL_DestroyWindow(s_sdlWin); s_sdlWin = nullptr; return; }
	if (s_display && s_window != None)
	{
		XDestroyWindow(s_display, s_window);
		s_window = None;
	}

	if (s_display)
	{
		XCloseDisplay(s_display);
		s_display = nullptr;
	}
}

std::optional<WindowInfo> GSRunner::GetPlatformWindowInfo()
{
	WindowInfo wi;
	if ((s_display && s_window != None) || s_sdlWin)
		wi = s_wi;
	else
		wi.type = WindowInfo::Type::Surfaceless;
	return wi;
}

void GSRunner::PumpPlatformMessages(bool forever)
{
	if (s_sdlWin) { ps2xSdlPump(forever); return; }
	if (!s_display)
		return;

	do
	{
		{ static bool einmal = false; if (!einmal) { einmal = true; ps2xraw::aktiv = ps2xraw::init(s_display); } }
		{   // test only (PS2X_KEYPLAN="20:Return,48:Escape"): feeds keys into the same ps2xKey path as real X key events
			static const char* plan = std::getenv("PS2X_KEYPLAN");
			if (plan && *plan)
			{
				struct T { double t; KeySym ks; int st; };
				static std::vector<T> v; static bool gelesen = false; static auto t0 = std::chrono::steady_clock::now();
				if (!gelesen) { gelesen = true; std::string a(plan); size_t i = 0;
					while (i < a.size()) { size_t k = a.find(',', i); if (k == std::string::npos) k = a.size(); std::string e = a.substr(i, k - i); size_t c = e.find(':');
						if (c != std::string::npos) { KeySym ks = XStringToKeysym(e.substr(c + 1).c_str()); if (ks != NoSymbol) v.push_back({std::atof(e.substr(0, c).c_str()), ks, 0}); } i = k + 1; } }
				const double jetzt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
				for (T& x : v)
				{
					if (x.st == 0 && jetzt >= x.t) { x.st = 1; std::fprintf(stderr, "[ps2x] keyplan %.1fs down %lx\n", jetzt, static_cast<unsigned long>(x.ks)); ps2xKey(x.ks, true, false); }
					else if (x.st == 1 && jetzt >= x.t + 0.15) { x.st = 2; ps2xKey(x.ks, false, false); }
				}
			}
		}
		while (XPending(s_display) > 0)
		{
			XEvent event;
			XNextEvent(s_display, &event);

			switch (event.type)
			{
				case ConfigureNotify:
				{
					const XConfigureEvent& configure = event.xconfigure;
					s_wi.surface_width = static_cast<u32>(configure.width);
					s_wi.surface_height = static_cast<u32>(configure.height);
					ps2xmenu::fensterGroesse();
					break;
				}
				case DestroyNotify:
					std::_Exit(0);
				case MapNotify:
					XSetInputFocus(s_display, s_window, RevertToParent, CurrentTime);
					break;
				case FocusIn:
					if (std::getenv("PS2X_KEYLOG"))
						std::fprintf(stderr, "[ps2x] focus gained\n");
					break;
				case KeyPress:
				case KeyRelease:
				{
					const KeySym ks = XLookupKeysym(&event.xkey, 0);
					const bool down = event.type == KeyPress;
					if (down)
					{
						static int s_keys = 0;
						if (s_keys++ == 0) Console.WriteLn("[ps2x] keyboard active");
						if (std::getenv("PS2X_KEYLOG")) std::fprintf(stderr, "[ps2x] key %lx\n", static_cast<unsigned long>(ks));
					}
					ps2xKey(ks, down, (event.xkey.state & Mod1Mask) != 0);
					break;
				}
				case GenericEvent:
					if (ps2xraw::aktiv && event.xcookie.extension == ps2xraw::opcode && XGetEventData(s_display, &event.xcookie))
					{
						if (event.xcookie.evtype == 17 && ps2xin::mausGefangen.load())
						{
							const auto* re = static_cast<const ps2xraw::XIRawEventT*>(event.xcookie.data);
							const double* v = re->raw_values; double dx = 0.0, dy = 0.0;
							for (int i = 0; i < re->valuators.mask_len * 8 && i < 2; ++i)
								if (re->valuators.mask[i >> 3] & (1u << (i & 7))) { if (i == 0) dx = *v; else dy = *v; ++v; }
							ps2xraw::restX += dx; ps2xraw::restY += dy;
							const int ix = static_cast<int>(ps2xraw::restX), iy = static_cast<int>(ps2xraw::restY);
							ps2xraw::restX -= ix; ps2xraw::restY -= iy;
							if (ix) ps2xin::mausDX.fetch_add(ix);
							if (iy) ps2xin::mausDY.fetch_add(iy);
						}
						XFreeEventData(s_display, &event.xcookie);
					}
					break;
				case MotionNotify:
					ps2xmenu::mouseX.store(event.xmotion.x);
					ps2xin::menuZeigerMs.store(ps2xin::jetztMs());
					ps2xmenu::mouseY.store(event.xmotion.y);
					// Steam Deck (Game Mode, Steam Input "joystick mouse" or trackpad as mouse): the first mouse movement in the
					// focused game window captures the mouse - a click was needed before (issue #5). Desktop PCs keep click-to-capture.
					if (!ps2xin::mausGefangen.load() && !ps2xin::menuMausAn() && ps2xMausWill() && !ps2xmenu::open.load() &&
					    (ps2xAufSteamDeck() ? !ps2xin::padSeitMaus() : ps2xin::mausZurueck()))
					{
						Window fw = None; int rv = 0; XGetInputFocus(s_display, &fw, &rv);
						if (fw == s_window &&
						    XGrabPointer(s_display, s_window, True, PointerMotionMask | ButtonPressMask | ButtonReleaseMask,
						                 GrabModeAsync, GrabModeAsync, s_window, None, CurrentTime) == GrabSuccess)
						{
							ps2xin::mausNeu.store(true);
							ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
							ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
							if (ps2xin::padFrei.exchange(false)) std::fprintf(stderr, "[maus] captured again by moving the mouse\n");
						}
					}
					if (ps2xin::mausGefangen.load())
					{
						// Relative movement to the last position. Near the edge move the pointer to the centre; the event caused by
						// that (exactly the centre) does not count. If warping does not work (some XWayland
						// versions), the movement is still right, only limited at the edge.
						static int s_lx = -1, s_ly = -1, s_warp = 0;
						const int w = static_cast<int>(s_wi.surface_width), h = static_cast<int>(s_wi.surface_height);
						const int cx = w / 2, cy = h / 2, x = event.xmotion.x, y = event.xmotion.y;
						if (s_warp > 0 && x == cx && y == cy) { s_warp = 0; s_lx = cx; s_ly = cy; break; }
						if (s_warp > 0 && --s_warp == 0) { /* warp did not arrive */ }
						if (s_lx >= 0 && ps2xin::mausNeu.exchange(false) == false && !ps2xraw::aktiv)
						{
							ps2xin::mausDX.fetch_add(x - s_lx); ps2xin::mausDY.fetch_add(y - s_ly);
						}
						s_lx = x; s_ly = y;
						if (s_warp == 0 && (x < w / 4 || x > w * 3 / 4 || y < h / 4 || y > h * 3 / 4))
						{
							XWarpPointer(s_display, None, s_window, 0, 0, 0, 0, cx, cy);
							s_warp = 8;
						}
					}
					break;
				case ButtonPress:
				case ButtonRelease:
				{
					const unsigned b = event.xbutton.button;
					const bool down = event.type == ButtonPress;
					if (down) XSetInputFocus(s_display, s_window, RevertToParent, CurrentTime);
					if (ps2xMausLernen(static_cast<int>(b), down)) break;
					if (b == 8 || b == 9) { if (ps2xin::mausGefangen.load()) ps2xMausTaste(static_cast<int>(b), down); break; }
					if (b >= 1 && b <= 3)
					{
						const u32 bit = (b == 1) ? 1u : (b == 3) ? 2u : 4u;
						if (down) ps2xmenu::mouseBtn.fetch_or(bit); else ps2xmenu::mouseBtn.fetch_and(~bit);
						if (ps2xin::mausGefangen.load())
							ps2xMausTaste(static_cast<int>(b), down);
						else if (ps2xin::menuMausAn() && !ps2xmenu::open.load() && (b == 1 || b == 3))
						{
							const u32 t = b == 1 ? ps2xin::CROSS : ps2xin::TRI;
							if (down) ps2xin::menuBtns.fetch_or(t); else ps2xin::menuBtns.fetch_and(~t);
						}
						else if (down && b == 1 && ps2xMausWill() &&
							XGrabPointer(s_display, s_window, True, PointerMotionMask | ButtonPressMask | ButtonReleaseMask,
								GrabModeAsync, GrabModeAsync, s_window, None, CurrentTime) == GrabSuccess)
						{
							// Capture: pointer confined to the window (under XWayland: pointer lock by the compositor)
							ps2xin::mausNeu.store(true);
							ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
							ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
						}
					}
					else if (down && (b == 4 || b == 5))
					{
						if (ps2xin::mausGefangen.load()) ps2xMausTaste(static_cast<int>(b), true);
						else if (ps2xin::menuMausAn() && !ps2xmenu::open.load()) ps2xin::menuRad.fetch_add(b == 4 ? 1 : -1);
						else ps2xmenu::wheel.fetch_add(b == 4 ? 1 : -1);
					}
					break;
				}
				case FocusOut:
					if (std::getenv("PS2X_KEYLOG"))
						std::fprintf(stderr, "[ps2x] focus lost\n");
					if (ps2xin::mausGefangen.exchange(false)) XUngrabPointer(s_display, CurrentTime);
					ps2xin::aktivA.store(0);
					ps2xin::keyBtns.store(0);
					ps2xin::keyStick.store(0);
					break;
				case ClientMessage:
					if (static_cast<Atom>(event.xclient.data.l[0]) == ps2xin::wmDelete)
					{
						Console.WriteLn("[ps2x] window closed -> quitting the game");
						std::fflush(nullptr);
						std::_Exit(0); // the memory card is written immediately when saving
					}
					break;
				default:
					break;
			}
		}

		if (s_shutdown_requested.load())
			return;

		if (forever)
		{
			// Mouse pointer: invisible in the game, visible in the menu (mouse control)
			static Cursor s_blank = None;
			static int s_cursorAus = -1;
			const int aus = ps2xmenu::open.load() ? 0 : 1;
			if (s_window != None && aus != s_cursorAus)
			{
				if (s_blank == None)
				{
					char z = 0;
					Pixmap pm = XCreateBitmapFromData(s_display, s_window, &z, 1, 1);
					XColor c{};
					s_blank = XCreatePixmapCursor(s_display, pm, pm, &c, &c, 0, 0);
					XFreePixmap(s_display, pm);
				}
				if (aus) XDefineCursor(s_display, s_window, s_blank); else XUndefineCursor(s_display, s_window);
				XFlush(s_display);
				s_cursorAus = aus;
			}
			if (ps2xin::mausGefangen.load() && !ps2xMausWill()) // menu opened / mouse aiming off -> release
			{
				if (ps2xin::padSeitMaus()) { std::fprintf(stderr, "[maus] released: gamepad in use\n"); ps2xin::padFrei.store(true); }
				ps2xin::wiederFangen.store(ps2xmenu::open.load() && !ps2xin::padSeitMaus());
				ps2xin::mausGefangen.store(false);
				for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i) ps2xin::impulse[i].store(0);
				XUngrabPointer(s_display, CurrentTime); XFlush(s_display);
			}
			else if (!ps2xin::mausGefangen.load() && ps2xin::wiederFangen.load() && !ps2xmenu::open.load())
			{
				ps2xin::wiederFangen.store(false);
				Window fw = None; int rv = 0; XGetInputFocus(s_display, &fw, &rv);
				if (fw == s_window && ps2xMausWill() &&
				    XGrabPointer(s_display, s_window, True, PointerMotionMask | ButtonPressMask | ButtonReleaseMask,
				                 GrabModeAsync, GrabModeAsync, s_window, None, CurrentTime) == GrabSuccess)
				{
					ps2xin::mausNeu.store(true);
					ps2xin::mausDX.store(0); ps2xin::mausDY.store(0);
					ps2xin::mausAktivMs.store(ps2xin::jetztMs()); ps2xin::mausGefangen.store(true);
				}
			}
			static u32 s_tick = 0;
			if ((++s_tick & 3u) == 0u)
				ps2xin::pollPad(); // Gamepad ~250 Hz
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	} while (forever && !s_shutdown_requested.load());
}

void GSRunner::StopPlatformMessagePump()
{
	s_shutdown_requested.store(true);
}
#endif // _WIN32
#endif // __APPLE__ / _WIN32 || __linux__


//////////////////////////////////////////////////////////////////////////
// ps2x API (the only exported symbols of the library)
//////////////////////////////////////////////////////////////////////////
// Hooks in the patched PCSX2 (ImGuiOverlays.cpp, GSDumpReplayer.cpp). Declared at file scope: inside the
// extern "C" export functions they would get C linkage, which on Windows (MSVC name mangling) does not match the definition.
extern void (*g_ps2xMenuDraw)();
extern void (*g_ps2xCpuHook)();

#ifdef _WIN32
#define PS2XGS_API extern "C" __declspec(dllexport)
#else
#define PS2XGS_API extern "C" __attribute__((visibility("default")))
#endif

// own TS2 renderer: the folder with the active replacement textures (packs + HD text, see assembleTextures) and a
// counter that changes whenever it was assembled again. Returns 0 while nothing was assembled yet.
PS2XGS_API int ps2xgs_texrepl_dir(char* buf, int n)
{
	if (!buf || n <= 1) return 0;
	std::string d; int g;
	{ std::lock_guard<std::mutex> lk(ps2xmenu::texDirMx); d = ps2xmenu::texDirAkt; g = ps2xmenu::texDirGen.load(); }
	if (d.empty())
		if (const char* t = std::getenv("PS2XGS_TEXDIR"); t && *t) { d = (std::filesystem::path(t) / ps2xmenu::envOr("PS2XGS_SERIAL", "SLUS-20314") / "replacements").string(); g = 1; }
	if (d.empty()) return 0;
	std::snprintf(buf, static_cast<size_t>(n), "%s", d.c_str());
	return g;
}
// own TS2 renderer, zero copy: shared GPU slots for its picture (returns the number of slots, 0 = copy path) and
// "slot k holds a finished picture of w x h" (see ps2xnull)
PS2XGS_API int ps2xgs_shared_alloc(unsigned long long bytes, int* fds, unsigned long long* sizes, unsigned char* uuid16)
{
	if (!fds || !sizes || bytes == 0) return 0;
	return ps2xnull::anlegen(bytes, fds, sizes, uuid16);
}
PS2XGS_API void ps2xgs_shared_ready(int slot, int width, int height)
{
#ifdef PS2X_NULLKOPIE
	if (slot < 0 || slot > 2 || width <= 0 || height <= 0) return;
	ps2xnull::w.store(width); ps2xnull::h.store(height); ps2xnull::bereit.store(slot); ps2xnull::letzteMs.store(ps2xosd::jetztMs());
	ps2xext::lastMs.store(ps2xosd::jetztMs()); ps2xfps::bilder.fetch_add(1, std::memory_order_relaxed);
	static const bool hiHz = [] { const char* e = std::getenv("TS2_GS_HZ"); return e && std::atoi(e) > 60; }();
	if (hiHz) { g_ps2xExtPacing.store(true, std::memory_order_relaxed); GSDumpReplayer::LivePresent(); }
#endif
}
// own TS2 renderer: the game's own finished picture, shown instead of PCSX2's (see ps2xext)
PS2XGS_API void ps2xgs_external_frame(const unsigned char* rgba, int width, int height, int stride)
{
	if (!rgba || width <= 0 || height <= 0) return;
	std::lock_guard<std::mutex> lk(ps2xext::mx);
	ps2xext::pixels.resize(static_cast<size_t>(width) * height * 4);
	for (int y = 0; y < height; ++y) std::memcpy(&ps2xext::pixels[static_cast<size_t>(y) * width * 4], rgba + static_cast<size_t>(y) * stride, static_cast<size_t>(width) * 4);
	ps2xext::w = width; ps2xext::h = height; ps2xext::neu = true;
	ps2xext::lastMs.store(ps2xosd::jetztMs()); ps2xfps::bilder.fetch_add(1, std::memory_order_relaxed);
	// TS2_GS_HZ above 60: the own renderer sends real and in-between frames at that rate and the window is presented
	// once per picture (not at the emulated vsync)
	static const bool hiHz = [] { const char* e = std::getenv("TS2_GS_HZ"); return e && std::atoi(e) > 60; }();
	if (hiHz)
	{
		g_ps2xExtPacing.store(true, std::memory_order_relaxed);
		GSDumpReplayer::LivePresent();
	}
}


static std::thread s_ps2x_cpu_thread;
static std::thread s_ps2x_pump_thread;
// When the DLL unloads / the process ends the threads are still running: a destroyed, still joinable std::thread calls
// std::terminate (Windows: abort -> 0xC0000409 on exit). This object is destroyed before the threads and detaches them.
static struct Ps2xThreadsLoesen
{
	~Ps2xThreadsLoesen()
	{
		for (std::thread* t : {&s_ps2x_cpu_thread, &s_ps2x_pump_thread})
			if (t->joinable()) t->detach();
#ifdef _WIN32
		if (s_win_thread.joinable()) s_win_thread.detach();
#endif
	}
} s_ps2x_threads_loesen;
static std::atomic<int> s_ps2x_ret{0};
static VMBootParameters s_ps2x_params;

#ifdef _WIN32

#include <crtdbg.h>
// Windows diagnosis: bridge log into a file (PCSX2's Windows console does not write to redirected output)
// and an own crash message for cases the CrashHandler (SEH) does not see: abort()/std::terminate/invalid
// CRT parameters otherwise end as 0xC0000409 without any trace.
namespace ps2xdiag
{
	static std::string s_log;
	static void zeile(const char* text)
	{
		if (!s_log.empty())
			if (std::FILE* f = std::fopen(s_log.c_str(), "ab")) { std::fputs(text, f); std::fputc('\n', f); std::fclose(f); }
		std::fputs(text, stderr); std::fputc('\n', stderr); std::fflush(stderr);
		OutputDebugStringA(text);
	}
	static void stapel(const char* grund)
	{
		char b[512];
		std::snprintf(b, sizeof(b), "[ps2xgs] ABSTURZ: %s (Thread %lu)", grund, GetCurrentThreadId());
		zeile(b);
		void* f[48] = {};
		const USHORT n = CaptureStackBackTrace(1, 48, f, nullptr);
		for (USHORT i = 0; i < n; ++i)
		{
			HMODULE m = nullptr; char name[MAX_PATH] = "?";
			if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(f[i]), &m) && m)
				GetModuleFileNameA(m, name, MAX_PATH);
			const char* kurz = std::strrchr(name, '\\');
			std::snprintf(b, sizeof(b), "  #%02u %s+0x%llx", i, kurz ? kurz + 1 : name,
				static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(f[i]) - reinterpret_cast<uintptr_t>(m)));
			zeile(b);
		}
	}
	static void beiAbort(int) { stapel("abort() (SIGABRT)"); }
	static void beiParameter(const wchar_t* expr, const wchar_t* fn, const wchar_t* file, unsigned line, uintptr_t)
	{
		char b[600];
		std::snprintf(b, sizeof(b), "ungueltiger CRT-Parameter: %ls in %ls (%ls:%u)", expr ? expr : L"?", fn ? fn : L"?", file ? file : L"?", line);
		stapel(b);
	}
	static void beiTerminate() { stapel("std::terminate (uncaught exception)"); std::abort(); }
	static LONG WINAPI beiAusnahme(EXCEPTION_POINTERS* e)
	{
		const DWORD c = e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionCode : 0;
		// only real errors (no debug/C++ exceptions that get caught)
		if (c == 0xC0000005 || c == 0xC0000409 || c == 0xC000001D || c == 0xC00000FD || c == 0xC0000374 || c == 0xC0000094)
		{
			char b[160];
			HMODULE m = nullptr; char name[MAX_PATH] = "?";
			void* adr = e->ExceptionRecord->ExceptionAddress;
			if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(adr), &m) && m)
				GetModuleFileNameA(m, name, MAX_PATH);
			const char* kurz = std::strrchr(name, '\\');
			std::snprintf(b, sizeof(b), "exception 0x%08lX at %s+0x%llx", c, kurz ? kurz + 1 : name,
				static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(adr) - reinterpret_cast<uintptr_t>(m)));
			stapel(b);
		}
		return EXCEPTION_CONTINUE_SEARCH;
	}
	static void installieren()
	{
		if (const char* p = std::getenv("PS2XGS_LOG"); p && *p) s_log = p;
		else if (const char* a = std::getenv("APPDATA"); a && *a)
		{
			const char* cn = std::getenv("PS2XGS_CFGNAME");
			s_log = std::string(a) + "\\" + ((cn && *cn) ? cn : "ts2-recomp");
			CreateDirectoryA(s_log.c_str(), nullptr);
			s_log += "\\bridge.log";
		}
		if (!s_log.empty()) if (std::FILE* f = std::fopen(s_log.c_str(), "wb")) std::fclose(f); // je Start neu
		signal(SIGABRT, beiAbort);
		_set_invalid_parameter_handler(beiParameter);
		std::set_terminate(beiTerminate);
		AddVectoredExceptionHandler(1, beiAusnahme);
		zeile("[ps2xgs] diagnostics on");
	}
}
#define PS2XDIAG(text) ps2xdiag::zeile(text)
#else
#define PS2XDIAG(text) ((void)0)
#endif

#ifdef _WIN32
// Laptops with two graphics chips (Intel + Nvidia/AMD): without a hint Windows hands a program the power-saving chip and
// the first DXGI adapter is the Intel one - the game then ran on it (measured on a GTX 1050 laptop: its helper window
// reported "Intel(R) HD Graphics 630"). Ask DXGI for the high-performance adapter and give its name to the renderer.
// PS2XGS_ADAPTER=<name> picks a card by name, PS2XGS_ADAPTER=default leaves the choice to Windows.
static std::string ps2xStarkeGrafikkarte()
{
	if (const char* e = std::getenv("PS2XGS_ADAPTER"); e && *e)
		return std::strcmp(e, "default") == 0 ? std::string() : std::string(e);
	std::string name;
	IDXGIFactory1* f1 = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f1))) || !f1)
		return name;
	IDXGIFactory6* f6 = nullptr;
	if (SUCCEEDED(f1->QueryInterface(__uuidof(IDXGIFactory6), reinterpret_cast<void**>(&f6))) && f6)
	{
		for (UINT i = 0;; ++i)
		{
			IDXGIAdapter1* a = nullptr;
			if (f6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), reinterpret_cast<void**>(&a)) != S_OK || !a)
				break;
			DXGI_ADAPTER_DESC1 d{};
			const bool ok = SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE);
			a->Release();
			if (ok) { name = StringUtil::WideStringToUTF8String(d.Description); break; }
		}
		f6->Release();
	}
	f1->Release();
	return name;
}
#endif

#if defined(__ANDROID__)
// Android: a crash in the bridge only shows the binary translator's frames in logcat (emulator) or none with a reason.
// This handler writes the caller frames of the faulting thread (module + offset, symbol if exported) to logcat first.
#include <android/log.h>
#include <unwind.h>
#include <csignal>
#include <dlfcn.h>
namespace ps2xabsturz
{
	static _Unwind_Reason_Code schritt(_Unwind_Context* c, void* arg)
	{
		int& n = *static_cast<int*>(arg);
		const uintptr_t pc = _Unwind_GetIP(c);
		if (!pc || n >= 40) return _URC_END_OF_STACK;
		Dl_info i{};
		if (dladdr(reinterpret_cast<void*>(pc), &i) && i.dli_fname)
			__android_log_print(ANDROID_LOG_ERROR, "ps2xgs", "  #%02d %s+0x%zx (%s)", n, i.dli_fname,
				static_cast<size_t>(pc - reinterpret_cast<uintptr_t>(i.dli_fbase)), i.dli_sname ? i.dli_sname : "?");
		else
			__android_log_print(ANDROID_LOG_ERROR, "ps2xgs", "  #%02d 0x%zx", n, static_cast<size_t>(pc));
		++n;
		return _URC_NO_REASON;
	}
	static void handler(int sig, siginfo_t* si, void*)
	{
		__android_log_print(ANDROID_LOG_ERROR, "ps2xgs", "signal %d (addr %p), call stack:", sig, si ? si->si_addr : nullptr);
		int n = 0;
		_Unwind_Backtrace(schritt, &n);
		signal(sig, SIG_DFL);
		raise(sig);
	}
	static void installieren()
	{
		struct sigaction sa{};
		sa.sa_sigaction = handler;
		sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
		// SIGSEGV/SIGBUS stay with PCSX2's page fault handler (fastmem/vtlb)
		for (int sig : {SIGABRT, SIGILL, SIGFPE, SIGTRAP})
			sigaction(sig, &sa, nullptr);
	}
}
#endif

// Texture cache key salt (part of the cache hash layout; do not change)
static const volatile unsigned char kPs2xCacheSalz[11] = {0x78, 0x59, 0x4F, 0x48, 0x55, 0x52, 0x55, 0x48, 0x45, 0x0D, 0x0F};
static std::atomic<unsigned> g_ps2xCacheSalzSumme{0};
#if defined(__ANDROID__)
// Android: window + pads from the runtime (NativeActivity), see GSRunner::CreatePlatformWindow and ps2xin::pollPad
PS2XGS_API void ps2xgs_android_window(void* window, int w, int h) { ps2xAndroidFenster(window, w, h); }
PS2XGS_API void ps2xgs_android_touch(int n, const float* punkte, float seitenverh) { ps2xtouch::setzen(n, punkte, seitenverh); }
// Gyro aiming (4 Dec): view turn in mouse counts from the runtime's gyroscope (only while no gamepad is in use)
PS2XGS_API void ps2xgs_android_look(float zx, float zy)
{
	if (ps2xin::androidBtns.load() || ps2xin::androidAxes.load() != 0x80808080u) return;
	if (ps2xin::jetztMs() - ps2xtouch::s_padMs.load() < 3000) return;
	const int g = ps2xtouch::s_gyroPct.load(); if (g <= 0) return;
	ps2xtouch::schwenkZaehler(zx * g / 100.0f, zy * g / 100.0f);
}
PS2XGS_API void ps2xgs_android_pad(unsigned int btns, unsigned int axes, int connected)
{
	ps2xin::androidBtns.store(btns); ps2xin::androidAxes.store(axes); ps2xin::androidDa.store(connected != 0);
}
#endif
PS2XGS_API int ps2xgs_start(const char* live_path, int renderer, float upscale, int widescreen)
{
	{ unsigned h = 2166136261u; for (unsigned i = 0; i < sizeof(kPs2xCacheSalz); ++i) h = (h ^ kPs2xCacheSalz[i]) * 16777619u; g_ps2xCacheSalzSumme.store(h); }
#ifdef _WIN32
	ps2xdiag::installieren();
	// Prozessende: PCSX2 laesst eigene Threads laufen (z. B. Texturersatz-Lader); deren statische std::thread-Objekte
	// would trigger std::terminate when the DLL unloads (0xC0000409 on exit). This atexit entry of the DLL
	// runs before all statically registered destructors registered earlier and ends the process right away.
	std::atexit([] { std::fflush(nullptr); TerminateProcess(GetCurrentProcess(), 0); });
#endif
	CrashHandler::Install(); // Absturz-Aufrufstapel ins Log (libbacktrace)
#if defined(__ANDROID__)
	ps2xabsturz::installieren();   // after PCSX2's handler, so this one sees the signal first
#endif
	GSRunner::InitializeConsole();
#ifdef _WIN32
	if (!ps2xdiag::s_log.empty()) Log::SetFileOutputLevel(LOGLEVEL_DEBUG, ps2xdiag::s_log + ".pcsx2");
#endif
	PS2XDIAG("[ps2xgs] start: console");
	if (!GSRunner::InitializeConfig())
	{
		Console.Error("ps2xgs: configuration failed");
		PS2XDIAG("[ps2xgs] start: configuration failed");
		return 0;
	}
	PS2XDIAG("[ps2xgs] start: configuration ok");
#ifdef _WIN32
	{
		const std::string karte = ps2xStarkeGrafikkarte();
		if (!karte.empty())
			s_settings_interface.SetStringValue("EmuCore/GS", "Adapter", karte.c_str());
		const std::string z = "[ps2xgs] graphics adapter: " + (karte.empty() ? std::string("(Windows default)") : karte);
		Console.WriteLn(z);
		PS2XDIAG(z.c_str());
	}
#endif
	// PS2XGS_SURFACELESS=1 (Testlaeufe): ohne sichtbares Fenster rendern, Screenshots gehen trotzdem
	const char *surfaceless = std::getenv("PS2XGS_SURFACELESS");
	ps2xmenu::load(upscale);
	{
		std::lock_guard<std::mutex> lk(ps2xmenu::m);
		if (ps2xmenu::cfg.fullscreen)
			ps2x_setenv("PS2XGS_FULLSCREEN", "1", 0);
	}
	PS2XDIAG("[ps2xgs] start: menu settings loaded");
	if (!(surfaceless && *surfaceless && *surfaceless != '0') && !GSRunner::CreatePlatformWindow())
	{
		Console.Error("ps2xgs: creating the window failed");
		PS2XDIAG("[ps2xgs] start: window failed");
		return 0;
	}
	PS2XDIAG("[ps2xgs] start: window ok");
	GSRunner::SettingsOverride();
	// The port paces itself (VBlank 50 Hz) -> no limiter of its own, no VSync wait in the GS (V-Sync optional in the menu)
	s_settings_interface.SetBoolValue("EmuCore/GS", "FrameLimitEnable", false);
	s_settings_interface.SetIntValue("EmuCore/GS", "Renderer", renderer);
	s_settings_interface.SetFloatValue("EmuCore/GS", "upscale_multiplier", upscale);
	if (widescreen)
		s_settings_interface.SetStringValue("EmuCore/GS", "AspectRatio", "16:9");
	s_settings_interface.SetBoolValue("EmuCore/GS", "OsdShowGSStats", false);
	s_settings_interface.SetIntValue("EmuCore/GS", "OsdMessagesPos", 0); // no PCSX2 on-screen messages (see toSettings)
	s_settings_interface.SetBoolValue("Logging", "EnableVerbose", false);
	// TimeSplitters 2 USA + PAL, from PCSX2's GameIndex.yaml ("Fixes slight texture misalignment"). Without a disc boot the
	// game database does not apply, so it is set here.
	if (const char* ser = std::getenv("PS2XGS_SERIAL"); !ser || !*ser || std::string_view(ser) == "SLUS-20314" || std::string_view(ser) == "SLES-50877")
	{
		s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks", true);
		s_settings_interface.SetIntValue("EmuCore/GS", "UserHacks_HalfPixelOffset", 2);
	}
	// Diagnose: PS2XGS_GSOPT="UserHacks_HalfPixelOffset=0;upscale_multiplier=3" setzt beliebige EmuCore/GS-Werte (Ganzzahl/Kommazahl)
	if (const char* o = std::getenv("PS2XGS_GSOPT"); o && *o)
	{
		std::string_view rest(o);
		while (!rest.empty())
		{
			const size_t sc = rest.find(';');
			const std::string_view kv = rest.substr(0, sc);
			rest = sc == std::string_view::npos ? std::string_view() : rest.substr(sc + 1);
			const size_t eq = kv.find('=');
			if (eq == std::string_view::npos) continue;
			const std::string k(kv.substr(0, eq)), v(kv.substr(eq + 1));
			if (!v.empty() && v[0] == '/') s_settings_interface.SetStringValue("EmuCore/GS", k.c_str(), v.c_str());   // paths (dump directories)
			else if (v.find('.') != std::string::npos) s_settings_interface.SetFloatValue("EmuCore/GS", k.c_str(), std::strtof(v.c_str(), nullptr));
			else s_settings_interface.SetIntValue("EmuCore/GS", k.c_str(), std::atoi(v.c_str()));
			if (k.rfind("UserHacks_", 0) == 0) s_settings_interface.SetBoolValue("EmuCore/GS", "UserHacks", true);
			Console.WriteLn(fmt::format("[ps2xgs] GS-Option {} = {}", k, v));
		}
	}
	// Game menu: take over saved settings (windowless test runs: unchanged, as before)
	// PS2XGS_CFG alone = test run with fixed menu settings (no sound device). PS2XGS_CFG_SPIEL=1: the game itself chose another
	// settings file (online co-op restart writes koop_einstellungen.ini): a normal session with sound (3 Dec, no sound after the co-op restart).
	const bool cfgTest = std::getenv("PS2XGS_CFG") != nullptr && !(std::getenv("PS2XGS_CFG_SPIEL") && *std::getenv("PS2XGS_CFG_SPIEL") == '1');
	if (cfgTest)
		s_settings_interface.SetIntValue("EmuCore/GS", "ScreenshotSize", 1); // Screenshot in interner Aufloesung
	if (!(surfaceless && *surfaceless && *surfaceless != '0') || cfgTest)
	{
		// Sound: SPU2 output through Cubeb (PulseAudio/PipeWire), 48 kHz, time stretching against crackling
		if (!cfgTest)
		{
#if defined(__ANDROID__)
			// Android: Oboe (AAudio/OpenSL through Google's library) like ARMSX2. With Cubeb (and with no backend line) the
			// SPU2 output was the Null stream on Android: no sound on OnePlus 13 and AYN Thor (5 Dec, log "Creating Null
			// audio stream"). The name list of the Android tree got "Oboe" for this (pcsx2/Host/AudioStream.cpp).
			s_settings_interface.SetStringValue("SPU2/Output", "Backend", "Oboe");
#else
			s_settings_interface.SetStringValue("SPU2/Output", "Backend", "Cubeb");
#endif
			s_settings_interface.SetIntValue("SPU2/Output", "BufferMS", 50);
			s_settings_interface.SetIntValue("SPU2/Output", "OutputLatencyMS", 20);
		}
		ps2xmenu::toSettings(s_settings_interface);
		// The port renders 16:9 (widescreen start): force a 16:9 output, but not over "fill window" (3) and "fit any screen"
		// (4, the default). Before, this line also overrode those two, so 16:10 (Steam Deck) and 21:9/32:9 windows showed the
		// game's window-shaped picture inside a 16:9 box with black bars, squashed, until a menu change re-applied the settings.
		if (widescreen)
		{
			int a; { std::lock_guard<std::mutex> lk(ps2xmenu::m); a = ps2xmenu::cfg.aspect; }
			if (a != 3 && a != 4)
				s_settings_interface.SetStringValue("EmuCore/GS", "AspectRatio", "16:9");
		}
		g_ps2xMenuDraw = &ps2xmenu::draw;
		ps2xmenu::active.store(true);
		g_ps2xCpuHook = &ps2xmenu::cpuHook;
		// Start menu: settings before playing (can be turned off in the menu)
		bool sm;
		{ std::lock_guard<std::mutex> lk(ps2xmenu::m); sm = ps2xmenu::cfg.startMenu; }
		// started from the launcher: settings were made there, the menu stays closed (ESC/F1 opens it)
		const bool vomLauncher = std::getenv("TS2_LAUNCHER") != nullptr;
		const bool tabTest = std::getenv("PS2XGS_MENU_TAB") != nullptr;   // test runs: open the menu on a given tab
		if ((sm && !cfgTest && !vomLauncher) || tabTest)
			ps2xmenu::open.store(true);
	}
	s_settings_interface.SetBoolValue("EmuCore", "WarnAboutUnsafeSettings", false); // no PCSX2 warning messages in the picture
	// Picture output: the game draws full frames, the PCRTC shows them as fields (SMODE2 INT=1, FFMD=0). PCSX2's
	// automatic deinterlacing (adaptive) makes moving characters jitter/"wobble" on screen, not visible in
	// screenshots. So: deinterlacing off = show the full frame directly. PS2X_DEINTERLACE=<0..9> for testing.
	{
		int di = 1; // GSInterlaceMode::Off
		if (const char* e = std::getenv("PS2X_DEINTERLACE"); e && *e) di = std::atoi(e);
		s_settings_interface.SetIntValue("EmuCore/GS", "deinterlace_mode", di);
	}
	{
		// HD-Texturen (Schrift, Logos, Menues): eigener Ordner, PCSX2-Austauschmechanismus
		std::string tex;
		if (const char* t = std::getenv("PS2XGS_TEXDIR"); t && *t) tex = t;
		else tex = ps2xmenu::texRoot();
		s_settings_interface.SetStringValue("Folders", "Textures", tex.c_str());
		EmuFolders::Textures = tex; // already set at start from the PCSX2 configuration
		{ const unsigned n = ps2xmenu::assembleTextures(); if (n) Console.WriteLn("[ps2x] textures: %u replacement files active (HD text/packs)", n); }
		s_settings_interface.SetBoolValue("EmuCore/GS", "LoadTextureReplacements", true);
		s_settings_interface.SetBoolValue("EmuCore/GS", "LoadTextureReplacementsAsync", true); // never load on the graphics thread (stutter); preloading at start prevents pop-in
		s_settings_interface.SetBoolValue("EmuCore/GS", "PrecacheTextureReplacements", true);
		const char* dump = std::getenv("PS2XGS_TEXDUMP");
		const bool d = dump && *dump == '1';
		s_settings_interface.SetBoolValue("EmuCore/GS", "DumpReplaceableTextures", d);
		s_settings_interface.SetBoolValue("EmuCore/GS", "DumpReplaceableMipmaps", false);
		s_settings_interface.SetBoolValue("EmuCore/GS", "DumpDirectTextures", true);
		s_settings_interface.SetBoolValue("EmuCore/GS", "DumpPaletteTextures", true);
		s_settings_interface.SetBoolValue("EmuCore/GS", "DumpTexturesWithFMVActive", false);
		Console.WriteLn(fmt::format("[ps2xgs] HD textures: {}{}", tex, d ? " (dumping on)" : ""));
	}

	s_ps2x_params.filename = live_path; // ends in ps2x_live.gs -> GSDumpReplayer live mode
	s_ps2x_cpu_thread = std::thread(CPUThreadMain, &s_ps2x_params, &s_ps2x_ret);
	PS2XDIAG("[ps2xgs] start: CPU thread started");
	s_ps2x_pump_thread = std::thread([] { GSRunner::PumpPlatformMessages(true); });
	// Wait until the VM (incl. SPU2) is ready: the port writes SPU2 registers right afterwards (sound driver start)
	// up to 30 s: on some drivers Vulkan first builds pipeline/shader caches on the first start
	int ms = 0;
	for (; ms < 30000 && !VMManager::HasValidVM(); ms += 10)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	if (VMManager::HasValidVM())
	{
		char b[64]; std::snprintf(b, sizeof(b), "[ps2xgs] start: VM ready (%d ms)", ms);
		PS2XDIAG(b);
	}
	else
		PS2XDIAG("[ps2xgs] start: VM not ready after 30 s");
	// PS2XGS_VM_PFLICHT=1 (Windows launcher): without a valid VM (e.g. the graphics device could not be created) report
	// failure so that the launcher can restart with another renderer instead of showing a black window
	if (const char* e = std::getenv("PS2XGS_VM_PFLICHT"); e && *e == '1' && !VMManager::HasValidVM())
		return 0;
	return 1;
}

PS2XGS_API void ps2xgs_transfer(int path, const unsigned char* data, unsigned int size)
{
	GSDumpReplayer::LivePush(0, static_cast<u8>(path), data, size);
}

// Hand over the calling thread's collected graphics packets (port: after every VU1 job and before every handover)
PS2XGS_API void ps2xgs_flush()
{
	GSDumpReplayer::LiveFlush();
}

// GS download for VIF1 DMA towards memory (games read VRAM back, e.g. TimeSplitters 2):
// hand over open packets, then read the VIF1 FIFO from the GS as PCSX2 does (BITBLTBUF/TRXPOS/TRXREG from the GS state)
PS2XGS_API void ps2xgs_read_fifo(unsigned char* mem, unsigned int qwc)
{
	GSDumpReplayer::LiveReadFifo(mem, qwc);   // on the CPU thread in packet order, waits for completion
}

// ps2x: GS download without stopping the EE (TS2 reads back every menu frame; the result is only needed at the VBlank)
PS2XGS_API void* ps2xgs_read_fifo_async(unsigned char* mem, unsigned int qwc)
{
	return GSDumpReplayer::LiveReadFifoAsync(mem, qwc);
}

PS2XGS_API void ps2xgs_read_fifo_wait(void* ticket)
{
	GSDumpReplayer::LiveReadFifoWait(static_cast<GSDumpReplayer::LiveReadFifoReq*>(ticket));
}

PS2XGS_API void ps2xgs_vsync(const unsigned char* regs0x2000, int field)
{
	// Preloading the replacement textures (texture packs): wait once at start until the loader thread is done instead of
	// loading during the first minutes in the menu (that stuttered). At most 45 s; PS2XGS_TEX_WARTEN=0 turns it off.
	static unsigned s_vsyncs = 0;
	// Remove PCSX2 notices that do not apply to the port (no PCSX2 patch database, input runs through the port
	// itself) again in the first seconds instead of showing them as an overlay top left
	if (s_vsyncs < 600 && (s_vsyncs % 15u) == 0u)
	{
		Host::RemoveKeyedOSDMessage("PatchesZipOpenWarning");
		Host::RemoveKeyedOSDMessage("ControllerNotConfigured");
	}
	if (++s_vsyncs == 120) // after the first frames (internal resolution known)
	{
		if (const char* c = std::getenv("PS2XGS_CAPTURE"); c && *c) ps2xhot::aufnahmeStart(c);
	}
	if (s_vsyncs == 20)
	{
		static const bool warten = [] { const char* e = std::getenv("PS2XGS_TEX_WARTEN"); return !(e && *e == '0'); }();
		const unsigned pending = GSTextureReplacements::PendingWorkerItems();
		if (warten && pending > 0)
		{
			const auto t0 = std::chrono::steady_clock::now();
			const bool ok = GSTextureReplacements::WaitForWorkerIdle(45000);
			Console.WriteLn("[ps2x] textures preloaded: %u files in %.1f s%s", pending,
				std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), ok ? "" : " (Zeitlimit)");
		}
	}
	// own renderer pacing ends when its pictures stop (menus before the bridge picture, renderer off)
	if (g_ps2xExtPacing.load(std::memory_order_relaxed) && ps2xosd::jetztMs() - ps2xext::lastMs.load() > 250)
		g_ps2xExtPacing.store(false, std::memory_order_relaxed);
	GSDumpReplayer::LivePush(3, 0, regs0x2000, 0x2000);
	GSDumpReplayer::LivePush(1, static_cast<u8>(field), nullptr, 0);
}

PS2XGS_API unsigned int ps2xgs_queue_size()
{
	return static_cast<unsigned int>(GSDumpReplayer::LiveQueueSize());
}

PS2XGS_API int ps2xgs_turbo() { return ps2xhot::turbo.load() ? 1 : 0; }
// The port says whether the game shows one of its own menus (no first-person view): mouse clicks/wheel then drive the menu.
PS2XGS_API void ps2xgs_menu_mode(int on)
{
	const bool neu = on != 0;
	if (ps2xin::menuModus.exchange(neu) != neu && !neu) { ps2xin::menuBtns.store(0); ps2xin::menuRad.store(0); }
}
PS2XGS_API void ps2xgs_capture_end() { ps2xhot::aufnahmeBeenden(); }

PS2XGS_API void ps2xgs_screenshot(const char* path)
{
	std::string p(path);
	// 11 Dec 2026: with the own renderer the full picture it sends (2x-4x real resolution, FSR) is saved as it is,
	// instead of PCSX2's frame (which only had the PS2 size). PS2XGS_SHOT_PCSX2=1 = the old way.
	static const bool alt = std::getenv("PS2XGS_SHOT_PCSX2") != nullptr;
#ifdef PS2X_NULLKOPIE
	// zero copy: the picture is not in CPU memory; PCSX2's frame holds it (merged at its full size)
	const bool nullAktiv = ps2xosd::jetztMs() - ps2xnull::letzteMs.load() < 500;
#else
	const bool nullAktiv = false;
#endif
	if (!alt && !nullAktiv && ps2xExtRecent())
	{
		std::vector<u32> px; int w = 0, h = 0;
		{
			std::lock_guard<std::mutex> lk(ps2xext::mx);
			w = ps2xext::w; h = ps2xext::h;
			if (w > 0 && h > 0 && ps2xext::pixels.size() >= static_cast<size_t>(w) * h * 4)
			{ px.resize(static_cast<size_t>(w) * h); std::memcpy(px.data(), ps2xext::pixels.data(), px.size() * 4); }
		}
		if (!px.empty())
		{
			for (u32& v : px) v |= 0xFF000000u;   // opaque
			RGBA8Image img(static_cast<u32>(w), static_cast<u32>(h), std::move(px));
			if (img.SaveToFile(p.c_str())) { Console.WriteLn(fmt::format("[ps2xgs] screenshot of the own picture {}x{}: {}", w, h, p)); return; }
		}
	}
	gsCall([p]() { ps2xShotAspect(); GSQueueSnapshot(p); });
}

// Input for the port: pressed PS2 buttons (1 = pressed) and sticks (lx, ly, rx, ry; 0x80 = centre).
// Gamepad and keyboard (in the game window) are merged. Returns 1 if a window/gamepad is present.
PS2XGS_API int ps2xgs_pad(unsigned short* pressed, unsigned char* axes4)
{
	u32 b = ps2xin::keyBtns.load() | ps2xin::padBtns.load() | ps2xin::menuBtns.load();
	{   // menu mouse wheel: one D-pad press of ~4 queries per notch
		static int s_mr = 0, s_mrDir = 0;
		if (s_mr > 0) { --s_mr; if (s_mr == 0) s_mr = -3; if (s_mrDir > 0) b |= ps2xin::UP; else b |= ps2xin::DOWN; }
		else if (s_mr < 0) ++s_mr;
		else { const int r = ps2xin::menuRad.load(); if (r != 0) { s_mrDir = r > 0 ? 1 : -1; ps2xin::menuRad.fetch_sub(s_mrDir); s_mr = 4; } }
	}
	{
		// Mouse wheel impulses: press the action for ~6 queries per notch, then release briefly
		static int s_halten = 0, s_akt = -1;
		if (s_halten > 0) { --s_halten; if (s_halten == 0) s_halten = -4; }
		else if (s_halten < 0) ++s_halten;
		else
			for (int i = 0; i < ps2xmenu::kAnzAktionen; ++i)
				if (ps2xin::impulse[i].load() > 0) { ps2xin::impulse[i].fetch_sub(1); s_akt = i; s_halten = 6; break; }
		// Zoom (hold) works like the aim button of the original: it brings up the scope at the zoom level the game
		// remembers (the first press shows the first level - checked against PCSX2, build/ref789). The zoom level itself is
		// changed with the mouse wheel while the zoom key is held (D-pad up/down in the original); without the zoom key the
		// wheel changes the weapon as before. Before, holding the key also held D-pad up, which zoomed in right away.
		const bool zh = ps2xin::zoomGehalten();
		if (s_halten > 0 && s_akt >= 0 && ps2xmenu::kAktionen[s_akt].wirkung == ps2xmenu::W_TASTE)
		{
			u32 w = ps2xmenu::kAktionen[s_akt].wert;
			if (zh && w == ps2xin::RIGHT) w = ps2xin::UP; else if (zh && w == ps2xin::LEFT) w = ps2xin::DOWN;
			b |= w;
		}
		const bool za = zh;
		ps2xosd::zoomAktiv.store(za);
		if (za) b |= ps2xin::L2;
	}
	u32 ax = ps2xin::padAxes.load();
	if (ps2xmenu::open.load() || ps2xmenu::latch.load())
	{
		// Menu open or just closed: the game gets nothing until everything is released
		if (!ps2xmenu::open.load() && b == 0 && (ps2xin::keyStick.load() == 0))
			ps2xmenu::latch.store(false);
		if (pressed) *pressed = 0;
		if (axes4) std::memset(axes4, 0x80, 4);
		return (s_display != nullptr || s_sdlWin != nullptr || ps2xin::padOn.load()) ? 1 : 0;
	}
	unsigned char a[4] = {static_cast<unsigned char>(ax), static_cast<unsigned char>(ax >> 8), static_cast<unsigned char>(ax >> 16), static_cast<unsigned char>(ax >> 24)};
	const u32 ks = ps2xin::keyStick.load();
	if (ks & 1) a[1] = 0x00; if (ks & 2) a[1] = 0xFF; if (ks & 4) a[0] = 0x00; if (ks & 8) a[0] = 0xFF;
	if (ks & 16) a[3] = 0x00; if (ks & 32) a[3] = 0xFF; if (ks & 64) a[2] = 0x00; if (ks & 128) a[2] = 0xFF;
	ps2xosd::btns.store(b);
	if (ps2xfeed::tab.load()) b |= static_cast<u32>(ps2xin::SELECT);   // Tab = Select: the game's own score screen (overlay scoreboard retired 10 Dec)
	if (pressed) *pressed = static_cast<unsigned short>(b);
	if (axes4) std::memcpy(axes4, a, 4); ps2xosd::axes.store(static_cast<u32>(a[0]) | (static_cast<u32>(a[1]) << 8) | (static_cast<u32>(a[2]) << 16) | (static_cast<u32>(a[3]) << 24));
	ps2xosd::keyBtns.store(ps2xin::keyBtns.load());
	{
		// Input log (letzter_start.log): on change, at most ~10/s -> diagnosing walking/stick
		static u32 s_last = 0xFFFFFFFFu, s_lastAx = 0;
		static auto s_t = std::chrono::steady_clock::now();
		const u32 axq = (a[0] >> 4) | ((a[1] >> 4) << 4) | ((a[2] >> 4) << 8) | ((a[3] >> 4) << 12);
		const auto now = std::chrono::steady_clock::now();
		if ((b != s_last || axq != s_lastAx) && now - s_t > std::chrono::milliseconds(100))
		{
			s_last = b; s_lastAx = axq; s_t = now;
			const long long jt = ps2xin::jetztMs();
			std::fprintf(stderr, "[Eingabe] tasten=%04x links=%02x/%02x rechts=%02x/%02x pad=%d tast=%02x maus=%d padvor=%lld mausvor=%lld\n", b, a[0], a[1], a[2], a[3],
				ps2xin::padOn.load() ? 1 : 0, ps2xin::keyStick.load(), ps2xin::mausGefangen.load() ? 1 : 0,
				jt - ps2xin::padAktivMs.load(), jt - ps2xin::mausAktivMs.load());
		}
	}
	return (s_display != nullptr || s_sdlWin != nullptr || ps2xin::padOn.load()) ? 1 : 0;
}

// Widescreen: 0 = the game decides, 1 = force 16:9, 2 = force 4:3
// ps2x: input per player (0 = as ps2xgs_pad, 1..3 = further gamepads). Returns 1 = gamepad present.
PS2XGS_API int ps2xgs_pad_n(int player, unsigned short* pressed, unsigned char* axes4)
{
	if (player <= 0)
		return ps2xgs_pad(pressed, axes4);
	if (player > 3 || !ps2xin::xOn[player - 1].load())
		return 0;
	const u32 ax = ps2xin::xAxes[player - 1].load();
	if (pressed) *pressed = static_cast<unsigned short>(ps2xin::xBtns[player - 1].load());
	if (axes4) { axes4[0] = ax & 0xFF; axes4[1] = (ax >> 8) & 0xFF; axes4[2] = (ax >> 16) & 0xFF; axes4[3] = (ax >> 24) & 0xFF; }
	return 1;
}

PS2XGS_API int ps2xgs_wide_mode()
{
	if (!ps2xmenu::active.load())
		return 0;
	int a;
	{ std::lock_guard<std::mutex> lk(ps2xmenu::m); a = ps2xmenu::cfg.aspect; }
	return (a == 0 || a == 4) ? 1 : a == 2 ? 2 : 0;
}
// Ultrawide (aspect option 4): width/height of the window x 1000, so the game renders with exactly that aspect ratio.
// 0 = not ultrawide (16:9 or 4:3 as before).
PS2XGS_API int ps2xgs_aspect_milli()
{
	if (!ps2xmenu::active.load())
		return 0;
	int a;
	{ std::lock_guard<std::mutex> lk(ps2xmenu::m); a = ps2xmenu::cfg.aspect; }
	if (a != 4 || s_wi.surface_width == 0 || s_wi.surface_height == 0)
		return 0;
	return static_cast<int>(static_cast<u64>(s_wi.surface_width) * 1000u / s_wi.surface_height);
}
// The game reports its video mode -> switch the output aspect ratio to match
PS2XGS_API void ps2xgs_game_wide(int wide)
{
	if (ps2xmenu::gameWide.exchange(wide != 0) != (wide != 0))
		ps2xmenu::applyPending.store(true);
}
// ---- Sound: SPU2 chip from PCSX2, driven by the port's IOP (registers, DMA, clock, interrupts) ----
extern void (*g_ps2xSpuIrqHook)(int); // IopIrq.cpp (globaler Namensraum!)
namespace ps2xspu
{
	std::atomic<u32> irqs{0}; // Bit 0 SPU-IRQ (INUM 9), Bit 1 DMA4 fertig, Bit 2 DMA7 fertig
	std::atomic<u64> nDma{0}, nDmaHw{0}, nIrq[3];
	void irqHook(int which) { irqs.fetch_or(1u << which); nIrq[which].fetch_add(1); }
	bool hooked = false;
	bool ready() { return VMManager::HasValidVM(); }
	void ensure()
	{
		if (!hooked)
		{
			g_ps2xSpuIrqHook = &irqHook;
			hooked = true;
		}
	}
}
static void ps2xspu_write_now(unsigned int addr, unsigned short value, unsigned int cycle)
{
	if (!ps2xspu::ready()) return;
	ps2xspu::ensure();
	psxRegs.cycle = cycle;
	SPU2write(addr, value);
	{
		// PS2X_SPULOG: activity of the sound driver (register writes, key-on) every 5 s
		static const bool log = std::getenv("PS2X_SPULOG") != nullptr;
		if (log)
		{
			static u64 n = 0, kon = 0;
			static auto last = std::chrono::steady_clock::now();
			++n;
			const u32 off = addr & 0x3FF;
			if ((off == 0x1A0 || off == 0x1A2) && value) ++kon;
			const auto now = std::chrono::steady_clock::now();
			if (now - last > std::chrono::seconds(5))
			{
				last = now;
				Console.WriteLn(fmt::format("[SPU2] {} Registerschreibungen, {} Key-On, {} DMA ({} KB), IRQ spu/dma4/dma7 {}/{}/{}", n, kon,
					ps2xspu::nDma.load(), ps2xspu::nDmaHw.load() / 512, ps2xspu::nIrq[0].load(), ps2xspu::nIrq[1].load(), ps2xspu::nIrq[2].load()));
				for (int c = 0; c < 2; ++c)
				{
					const V_Core& k = Cores[c];
					std::string vs;
					for (int v = 0; v < 24; ++v)
					{
						const V_Voice& vo = k.Voices[v];
						if (vo.ADSR.Phase == 0) continue;
						int nz = 0;
						for (u32 i = 0; i < 0x1000; ++i) nz += _spu2mem[(vo.StartA + i) & 0xFFFFF] != 0;
						vs += fmt::format(" v{}[a={:x} nz={} n={:x} p={:x} vol={}/{} env={} g={}/{}]", v, vo.StartA, nz, vo.NextA, vo.Pitch,
							vo.Volume.Left.Value, vo.Volume.Right.Value, vo.ADSR.Value, k.VoiceGates[v].DryL, k.VoiceGates[v].DryR);
					}
					Console.WriteLn(fmt::format("[SPU2] Kern{}: irq={} irqa={:x} master={}/{} inp={}/{} ext={}/{} fx={} admactl={:x} dry snd/inp/ext {}/{} {}/{} {}/{}{}", c,
						k.IRQEnable, k.IRQA, k.MasterVol.Left.Value, k.MasterVol.Right.Value, k.InpVol.Left, k.InpVol.Right, k.ExtVol.Left, k.ExtVol.Right, k.FxEnable,
						k.AutoDMACtrl, k.DryGate.SndL, k.DryGate.SndR, k.DryGate.InpL, k.DryGate.InpR, k.DryGate.ExtL, k.DryGate.ExtR, vs));
				}
			}
		}
	}
}
static unsigned short ps2xspu_read_now(unsigned int addr, unsigned int cycle)
{
	if (!ps2xspu::ready()) return 0;
	ps2xspu::ensure();
	psxRegs.cycle = cycle;
	const u16 r = SPU2read(addr);
	{
		// PS2X_SPUBUSYLOG: libsd-Belegtpruefung (ATTR-DMA-Bits 0x30, ADMAS) sichtbar machen
		static const bool bl = std::getenv("PS2X_SPUBUSYLOG") != nullptr;
		static int bn = 0;
		const u32 off = addr & 0x3FF;
		if (bl && bn < 400 && ((off == 0x19A && (r & 0x30)) || (off == 0x1B0 && r)))
		{
			++bn;
			Console.WriteLn(fmt::format("[SPU2-BELEGT] addr={:x} wert={:x}", addr, r));
		}
	}
	return r;
}
// DMA: core 0 = DMA4, 1 = DMA7; toSpu = 1 Speicher -> SPU2; halfwords = Anzahl 16-Bit-Woerter
static void ps2xspu_dma_now(int core, unsigned short* mem, unsigned int halfwords, int toSpu, unsigned int cycle)
{
	if (!ps2xspu::ready()) { ps2xspu::irqs.fetch_or(core == 0 ? 2u : 4u); return; }
	ps2xspu::ensure();
	ps2xspu::nDma.fetch_add(1); ps2xspu::nDmaHw.fetch_add(halfwords);
	psxRegs.cycle = cycle;
	if (core == 0) HW_DMA4_CHCR |= 0x01000000; else HW_DMA7_CHCR |= 0x01000000;
	{
		static const bool dlog = std::getenv("PS2X_SPUDMALOG") != nullptr;
		static int dn = 0;
		if (dlog && dn < 400)
		{
			++dn;
			int nz = 0;
			for (u32 i = 0; i < halfwords; ++i) nz += mem[i] != 0;
			Console.WriteLn(fmt::format("[SPU2-DMA] kern{} {} tsa={:x} aktiv={:x} hw={} nz={} adma={:x} rest={}", core, toSpu ? "->SPU" : "<-SPU",
				Cores[core].TSA, Cores[core].ActiveTSA, halfwords, nz, Cores[core].AutoDMACtrl, Cores[core].ReadSize));
		}
	}
	if (toSpu)
	{
		if (core == 0) SPU2writeDMA4Mem(mem, halfwords); else SPU2writeDMA7Mem(mem, halfwords);
		// Copy normal (non-auto) DMA into SPU2 memory completely and at once. PCSX2 otherwise copies in 0x100-word
		// pieces over the transfer time while still reading from IOP memory. The port reports the DMA to the game
		// as done right away (IOP time hardly advances during RPC bursts); the game then immediately overwrites the buffer with the
		// next sound bank part. Completion (IRQA check, DMA IRQ) happens at the next SPU2 tick as usual.
		V_Core& k = Cores[core];
		if (!k.AdmaInProgress)
		{
			for (int guard = 0; k.ReadSize && guard < 65536; ++guard)
				k.FinishDMAwrite();
			k.LastClock = psxRegs.cycle;
			k.DMAICounter = 1;
			k.Regs.STATX |= 0x80;
			k.Regs.STATX &= ~0x400;
		}
	}
	else
	{
		if (core == 0) SPU2readDMA4Mem(mem, halfwords); else SPU2readDMA7Mem(mem, halfwords);
	}
}
static void ps2xspu_async_now(unsigned int cycle)
{
	if (!ps2xspu::ready()) return;
	ps2xspu::ensure();
	psxRegs.cycle = cycle;
	SPU2async();
}

// ---- SPU2 thread (PS2X_SPU2_THREAD=1, item 6 of the native plan) ----
// The IOP (game thread) only queues what it does to the SPU2 (register writes, DMA into SPU2 memory, the clock ticks);
// mixing runs on its own thread in exactly the same order with the same cycle stamps, so the SPU2 state and the sound
// are bit-identical. The game thread waits for the queue to be empty only where it needs the SPU2's answer: register
// reads and DMA out of SPU2 memory. While a core has its SPU2 interrupt or auto-DMA switched on, every call runs
// synchronously as before (those deliver interrupts to the IOP on an exact cycle). The SPU2's own DMA-done message is
// dropped by the port anyway (IopMemory::consumeSpuDmaIgnore), so it may arrive a little later.
bool g_ps2xSpuHashOn = std::getenv("PS2X_SPUHASH") != nullptr;
u64 g_ps2xSpuHash = 0xcbf29ce484222325ull, g_ps2xSpuHashN = 0;
namespace ps2xspuT
{
	// v3: exactly the calls the IOP makes (every clock tick too), in order, but no wake-up per message: the SPU2 thread
	// looks every 0.2 ms and works off what has come in. A register read takes the lock and does whatever is still
	// queued itself, so it never waits for the other thread to wake up.
	struct Cmd { u32 kind, addr, cycle, n; int core; u16 val; u16* data; };
	constexpr u64 N = 1u << 16;
	Cmd ring[N];
	std::atomic<u64> head{0}, tail{0};
	std::atomic<bool> stop{false};
	std::atomic_flag lock = ATOMIC_FLAG_INIT;
	std::thread th;
	bool started = false;
	// game-thread shadow of what forces synchronous mode: ATTR bit 6 (IRQ enable), ADMAS (auto DMA) per core
	bool attrIrq[2] = {false, false}, adma[2] = {false, false};
	std::atomic<u64> nHelp{0}, nHelped{0}, nSync{0};
	// DMA-done interrupt timing: in the old way the SPU2 raises it inside the first call after the DMA whose cycle is
	// later, and the IOP takes it right after that call. While such an interrupt is outstanding, ps2xspu_take_irqs
	// therefore works off the queue itself, so the IOP sees the bit at exactly the same call as before.
	u32 lastCycle = 0;          // cycle of the last message worked off (under the lock)
	bool dmaOpen = false;       // game thread: a DMA is queued whose interrupt may still come
	u32 dmaCycle = 0;
	bool enabled()
	{
		// on by default since 10 Dec (exact, measured -9 to -11 % game thread); PS2X_SPU2_THREAD=0 = old way
		static const bool e = [] { const char* v = std::getenv("PS2X_SPU2_THREAD"); return !(v && *v == '0'); }();
		return e;
	}
	bool syncMode() { return attrIrq[0] || attrIrq[1] || adma[0] || adma[1]; }
	void acquire()
	{
		while (lock.test_and_set(std::memory_order_acquire))
		{
#if defined(_M_X86) || defined(__x86_64__)
			_mm_pause();
#endif
		}
	}
	void release() { lock.clear(std::memory_order_release); }
	void exec(const Cmd& c)
	{
		switch (c.kind)
		{
			case 0: ps2xspu_write_now(c.addr, c.val, c.cycle); break;
			case 1: ps2xspu_async_now(c.cycle); break;
			case 2: ps2xspu_dma_now(c.core, c.data, c.n, 1, c.cycle); delete[] c.data; break;
		}
	}
	// under the lock: work off the queue (at most max messages)
	u64 workOff(u64 max)
	{
		u64 t = tail.load(std::memory_order_relaxed), done = 0;
		const u64 h = head.load(std::memory_order_acquire);
		while (t != h && done < max)
		{
			exec(ring[t & (N - 1)]);
			lastCycle = ring[t & (N - 1)].cycle;
			++t; ++done;
		}
		tail.store(t, std::memory_order_release);
		return done;
	}
	void run()
	{
		while (!stop.load(std::memory_order_relaxed))
		{
			if (head.load(std::memory_order_acquire) == tail.load(std::memory_order_relaxed))
			{
				std::this_thread::sleep_for(std::chrono::microseconds(200));
				continue;
			}
			bool got = true;
			while (lock.test_and_set(std::memory_order_acquire))
			{
				if (stop.load(std::memory_order_relaxed)) { got = false; break; }
#if defined(_M_X86) || defined(__x86_64__)
				_mm_pause();
#endif
			}
			if (!got) break;
			workOff(32);
			release();
		}
	}
	void start()
	{
		if (started) return;
		started = true;
		th = std::thread([] { Threading::SetNameOfCurrentThread("SPU2"); run(); });
		// program end without ps2xgs_stop: stop and join the thread before static objects go away (a joinable
		// std::thread at exit would call std::terminate)
		std::atexit([] { stop.store(true); if (th.joinable()) th.join(); });
		Console.WriteLn("[SPU2] own thread for mixing active (PS2X_SPU2_THREAD=0 switches it off)");
	}
	void push(const Cmd& c)
	{
		start();
		const u64 h = head.load(std::memory_order_relaxed);
		if (h - tail.load(std::memory_order_acquire) >= N)
		{
			acquire(); workOff(N); release();
		}
		ring[h & (N - 1)] = c;
		head.store(h + 1, std::memory_order_release);
	}
	// game thread: take the lock and do what is still queued; the caller then works on the SPU2 itself and calls release()
	void own()
	{
		if (!started) return;
		acquire();
		if (head.load(std::memory_order_relaxed) != tail.load(std::memory_order_relaxed))
		{
			nHelp.fetch_add(1, std::memory_order_relaxed);
			nHelped.fetch_add(workOff(N), std::memory_order_relaxed);
		}
	}
	void unown() { if (started) release(); }
	void halt()
	{
		if (!started) return;
		stop.store(true);
		if (th.joinable()) th.join();
		acquire(); workOff(N); release();
		started = false;
		stop.store(false);
	}
	void shadowWrite(u32 addr, u16 value)
	{
		const u32 off = addr & 0x7FF;
		if (off >= 0x760) return;
		const int core = off >= 0x400 ? 1 : 0;
		const u32 o = off & 0x3FF;
		if (o == 0x19A) attrIrq[core] = (value >> 6) & 1;
		else if (o == 0x1B0) adma[core] = (value & 3) != 0;
	}
}
PS2XGS_API void ps2xspu_write(unsigned int addr, unsigned short value, unsigned int cycle)
{
	if (!ps2xspuT::enabled()) { ps2xspu_write_now(addr, value, cycle); return; }
	if (!ps2xspu::ready()) return;
	ps2xspuT::shadowWrite(addr, value);
	if (ps2xspuT::syncMode()) { ps2xspuT::own(); ps2xspuT::nSync.fetch_add(1, std::memory_order_relaxed); ps2xspu_write_now(addr, value, cycle); ps2xspuT::unown(); return; }
	ps2xspuT::push({0, addr, cycle, 0, 0, value, nullptr});
}
PS2XGS_API unsigned short ps2xspu_read(unsigned int addr, unsigned int cycle)
{
	ps2xspuT::own();
	const unsigned short r = ps2xspu_read_now(addr, cycle);
	ps2xspuT::unown();
	if (g_ps2xSpuHashOn)
	{
		static u64 h = 0xcbf29ce484222325ull, n = 0;
		h = (h ^ ((u64)(addr & 0x7FF) << 16 | r)) * 0x100000001B3ull;
		if ((++n & 0x3FFFu) == 0)
			Console.WriteLn(fmt::format("[SPU2-RHASH] n={} h={:016x} help={} helped={} sync={}", n, h, ps2xspuT::nHelp.load(), ps2xspuT::nHelped.load(), ps2xspuT::nSync.load()));
	}
	return r;
}
PS2XGS_API void ps2xspu_dma(int core, unsigned short* mem, unsigned int halfwords, int toSpu, unsigned int cycle)
{
	if (!ps2xspuT::enabled() || !toSpu || ps2xspuT::syncMode() || !ps2xspu::ready())
	{
		ps2xspuT::own();
		ps2xspu_dma_now(core, mem, halfwords, toSpu, cycle);
		ps2xspuT::unown();
		return;
	}
	u16* copy = new u16[halfwords ? halfwords : 1];
	std::memcpy(copy, mem, halfwords * sizeof(u16));
	ps2xspuT::push({2, 0, cycle, halfwords, core, 0, copy});
	ps2xspuT::dmaOpen = true;
	ps2xspuT::dmaCycle = cycle;
}
PS2XGS_API void ps2xspu_async(unsigned int cycle)
{
	if (!ps2xspuT::enabled()) { ps2xspu_async_now(cycle); return; }
	if (!ps2xspu::ready()) return;
	if (ps2xspuT::syncMode()) { ps2xspuT::own(); ps2xspu_async_now(cycle); ps2xspuT::unown(); return; }
	ps2xspuT::push({1, 0, cycle, 0, 0, 0, nullptr});
}
PS2XGS_API unsigned int ps2xspu_take_irqs()
{
	if (ps2xspuT::dmaOpen)
	{
		ps2xspuT::own();
		// open until a message with a later cycle than the DMA has been worked off (that call raises the interrupt)
		if (static_cast<int>(ps2xspuT::lastCycle - ps2xspuT::dmaCycle) > 0 && ps2xspuT::head.load() == ps2xspuT::tail.load())
			ps2xspuT::dmaOpen = false;
		ps2xspuT::unown();
	}
	return ps2xspu::irqs.exchange(0);
}

// Game options for the port (id 0 = camera blur, 1 = TS2 motion trail). Without an active menu (test runs): fallback.
// Online+ hit/kill sounds: short synthesized clicks on an own SDL audio stream (independent of the SPU2 output)
namespace ps2xklang
{
	std::mutex m; SDL_AudioStream* st = nullptr; bool versucht = false;
	void spiele(bool kill)
	{
		int vol; bool an; { std::lock_guard<std::mutex> lk(ps2xmenu::m); an = ps2xmenu::cfg.impact != 0 && ps2xmenu::cfg.impactSound != 0; vol = ps2xmenu::cfg.volume; }
		static const bool env = [] { const char* e = std::getenv("TS2_IMPACT"); return e && *e == '1'; }();
		if ((!an && !env) || !ps2xmenu::onlinePlus()) return;
		std::lock_guard<std::mutex> lk(m);
		if (!st && !versucht)
		{
			versucht = true;
			if (SDL_InitSubSystem(SDL_INIT_AUDIO))
			{
				const SDL_AudioSpec sp{SDL_AUDIO_F32, 1, 48000};
				st = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sp, nullptr, nullptr);
				if (st) SDL_ResumeAudioStreamDevice(st);
			}
		}
		if (!st) return;
		// hit: bright 2.6 kHz tick with a short 900 Hz body (50 ms); kill: tick + low thump (120 ms). Louder since 1.1.1.
		const int n = kill ? 5760 : 2400; std::vector<float> b(n);
		const float g = 0.55f * std::clamp(vol, 0, 200) / 100.0f;
		for (int i = 0; i < n; ++i)
		{
			const float t = i / 48000.0f;
			float v = std::sin(6.2831853f * 2600.0f * t) * std::exp(-t * 140.0f) + 0.5f * std::sin(6.2831853f * 900.0f * t) * std::exp(-t * 90.0f);
			if (kill) v = 0.6f * v + std::sin(6.2831853f * (140.0f - 260.0f * t) * t) * std::exp(-t * 22.0f) + 0.4f * std::sin(6.2831853f * 1800.0f * t) * std::exp(-(t - 0.04f) * (t - 0.04f) * 9000.0f);
			b[i] = std::clamp(v * g, -1.0f, 1.0f);
		}
		SDL_PutAudioStreamData(st, b.data(), static_cast<int>(b.size() * sizeof(float)));
	}
}
namespace ps2xklang
{
	// announcer sting: rising square-ish arpeggio, more notes for bigger streaks
	void fanfare(int stufe)
	{
		int vol; bool an; { std::lock_guard<std::mutex> lk(ps2xmenu::m); an = ps2xmenu::cfg.impact != 0 && ps2xmenu::cfg.impactSound != 0; vol = ps2xmenu::cfg.volume; }
		static const bool env = [] { const char* e = std::getenv("TS2_IMPACT"); return e && *e == '1'; }();
		if ((!an && !env) || !ps2xmenu::onlinePlus()) return;
		std::lock_guard<std::mutex> lk(m);
		if (!st && !versucht)
		{
			versucht = true;
			if (SDL_InitSubSystem(SDL_INIT_AUDIO))
			{
				const SDL_AudioSpec sp{SDL_AUDIO_F32, 1, 48000};
				st = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sp, nullptr, nullptr);
				if (st) SDL_ResumeAudioStreamDevice(st);
			}
		}
		if (!st) return;
		static const float noten[] = {523.25f, 659.25f, 783.99f, 1046.5f, 1318.5f};
		const int nN = std::clamp(stufe + 1, 2, 5); const int lang = 3600; // 75 ms per note
		std::vector<float> b(static_cast<size_t>(nN * lang + 9600), 0.0f);
		const float g = 0.22f * std::clamp(vol, 0, 200) / 100.0f;
		for (int k = 0; k < nN; ++k)
		{
			const int dauer = (k == nN - 1) ? lang + 9600 : lang;
			for (int i = 0; i < dauer; ++i)
			{
				const float t = i / 48000.0f; const float ph = noten[k] * t;
				float v = (ph - std::floor(ph) < 0.5f ? 1.0f : -1.0f) * 0.45f + std::sin(6.2831853f * ph) * 0.55f;
				v *= std::min(1.0f, t * 400.0f) * std::exp(-t * (k == nN - 1 ? 6.0f : 18.0f));
				b[static_cast<size_t>(k * lang + i)] += std::clamp(v * g, -1.0f, 1.0f);
			}
		}
		SDL_PutAudioStreamData(st, b.data(), static_cast<int>(b.size() * sizeof(float)));
	}
}
namespace ps2xstats
{
	std::mutex m; bool geladen = false; long long s_xp = 0; int s_kills = 0, s_hits = 0;
	std::string pfad() { return ps2xmenu::dir() + "/stats.ini"; }
	void laden()
	{
		if (geladen) return; geladen = true;
		std::ifstream f(pfad()); std::string l;
		while (std::getline(f, l)) { const size_t e = l.find('='); if (e == std::string::npos) continue; const std::string k = l.substr(0, e); const long long v = std::atoll(l.c_str() + e + 1);
			if (k == "xp") s_xp = v; else if (k == "kills") s_kills = static_cast<int>(v); else if (k == "hits") s_hits = static_cast<int>(v); }
	}
	void speichern() { std::ofstream f(pfad()); f << "xp=" << s_xp << "\nkills=" << s_kills << "\nhits=" << s_hits << "\n"; }
	long long xpFuer(int lvl) { return 250LL * lvl * (lvl - 1); }   // XP needed to reach a level: 0, 500, 1500, 3000, ...
	int levelVon(long long x) { int l = 1; while (l < 50 && xpFuer(l + 1) <= x) ++l; return l; }
	int level() { std::lock_guard<std::mutex> lk(m); laden(); return levelVon(s_xp); }
	long long xp() { std::lock_guard<std::mutex> lk(m); laden(); return s_xp; }
	int kills() { std::lock_guard<std::mutex> lk(m); laden(); return s_kills; }
	int hits() { std::lock_guard<std::mutex> lk(m); laden(); return s_hits; }
	void dazu(long long n, bool istKill)
	{
		int vor, nach;
		{ std::lock_guard<std::mutex> lk(m); laden(); vor = levelVon(s_xp); s_xp += n; if (istKill) ++s_kills; else ++s_hits; nach = levelVon(s_xp); if (istKill || s_hits % 10 == 0) speichern(); }
		if (nach > vor) ps2xhot::toast(fmt::format("LEVEL UP  {}  -  {}", nach, ps2xRang(nach)));
	}
	void treffer() { dazu(10, false); }
	// server copy of the Online+ profile (same player on another computer, or local data lost): keep the higher values
	void abgleich(long long xpS, long long kS, long long hS)
	{
		int vor, nach;
		{ std::lock_guard<std::mutex> lk(m); laden(); vor = levelVon(s_xp); bool neu = false;
		  if (xpS > s_xp) { s_xp = xpS; neu = true; } if (kS > s_kills) { s_kills = static_cast<int>(kS); neu = true; } if (hS > s_hits) { s_hits = static_cast<int>(hS); neu = true; }
		  nach = levelVon(s_xp); if (neu) speichern(); }
		if (nach > vor) ps2xhot::toast(fmt::format("LEVEL {}  -  {}", nach, ps2xRang(nach)));
	}
	void bonus(long long n)
	{
		int vor, nach;
		{ std::lock_guard<std::mutex> lk(m); laden(); vor = levelVon(s_xp); s_xp += n; nach = levelVon(s_xp); speichern(); }
		if (nach > vor) ps2xhot::toast(fmt::format("LEVEL UP  {}  -  {}", nach, ps2xRang(nach)));
	}
	void kill() { dazu(100, true); }
}
// 17 Dec 2026: the monitor height without starting the bridge (the own renderer starts first and needs it for "Auto")
PS2XGS_API int ps2xgs_monitor_height()
{
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__APPLE__)
	return ps2xMonitorHoehe();
#else
	return 0;
#endif
}
PS2XGS_API int ps2xgs_option(int id, int fallback)
{
	if (id == 9) { ps2xosd::ego.store(fallback != 0); return fallback; } // Message from the game: first-person view with the mouse active
	if (id == 61) { ps2xosd::egoKlassisch.store(fallback != 0); return fallback; } // #54: first-person hip fire without the mouse layer
	// Refresh rate of the display the window is on, in mHz, while V-Sync is on (0 otherwise). The port then runs its VBlank
	// at that rate when it is close to the game's (PCSX2 "Sync to host refresh rate"): a 60 Hz VBlank against a 59.94 Hz or
	// 60.01 Hz display drops or doubles a frame every few seconds, seen as bouncing/jitter while turning.
	if (id == 60)
	{
		bool vs; { std::lock_guard<std::mutex> lk(ps2xmenu::m); vs = ps2xmenu::cfg.vsync; }
		float hz = g_gs_device ? g_gs_device->GetWindowInfo().surface_refresh_rate : 0.0f;
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__APPLE__)
		// 19 Dec 2026 (user's KDE Wayland, j5002: "display reported 0 Hz", so the host sync never ran there): the native Wayland
		// window (SDL) never filled in the refresh rate. Asked from SDL: the current mode of the display the window is on now.
		if (hz <= 1.0f && s_sdlWin)
			if (const SDL_DisplayID d = SDL_GetDisplayForWindow(static_cast<SDL_Window*>(s_sdlWin)))
				if (const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(d)) hz = m->refresh_rate;
#endif
		return (vs && hz > 1.0f && hz < 1000.0f) ? static_cast<int>(hz * 1000.0f + 0.5f) : 0;
	}
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__APPLE__)
	if (id == 72) return ps2xMonitorHoehe();
#else
	if (id == 72) return ps2xext::monitorH.load();
#endif   // own renderer "auto" resolution: pixel height of the game's monitor, 0 = unknown
	if (id == 71) return ps2xext::rechteck.load();   // own renderer: size of the picture rectangle in window pixels (w << 16 | h), 0 = unknown
	if (id == 10) return ps2xosd::zoomAktiv.load() ? 1 : 0;
	if (id == 70) { std::lock_guard<std::mutex> lk(ps2xmenu::m); return ps2xmenu::cfg.filter; }   // own renderer: texture filter of the menu
	if (id == 19) { static const bool lg = std::getenv("TS2_IMPACT_LOG") != nullptr; if (lg) std::fprintf(stderr, "[Online+] damage %d\n", fallback); ps2xosd::schadenStaerke.store(std::clamp(fallback, 1, 100)); ps2xosd::schadenMs.store(ps2xosd::jetztMs()); return fallback; } // player took damage
	if (id == 20) { if (ps2xosd::todN.exchange(fallback) != fallback) { std::lock_guard<std::mutex> lk(ps2xosd::am); ps2xosd::serie = 0; ps2xosd::kette = 0; } return fallback; } // player died
	if (id == 28)   // Online+ in-game server browser: refresh the list (0 = ready, 1 = still searching)
	{
		if (fallback == 1 && !ps2xmenu::online::laeuft.load()) { ps2xmenu::Cfg c0; { std::lock_guard<std::mutex> lk(ps2xmenu::m); c0 = ps2xmenu::cfg; } ps2xmenu::online::aktualisieren(c0.onlineFavs, c0.onlineServer); }
		return ps2xmenu::online::laeuft.load() ? 1 : 0;
	}
	if (id == 24) return ps2xstats::level();   // Online+ lobby: profile values for the in-game panel
	if (id == 25) return static_cast<int>(std::min<long long>(ps2xstats::xp(), 2000000000LL));
	if (id == 26) return ps2xstats::kills();
	if (id == 27) { const int lv = ps2xstats::level(); return lv >= 50 ? static_cast<int>(std::min<long long>(ps2xstats::xp(), 2000000000LL)) : static_cast<int>(ps2xstats::xpFuer(lv + 1)); }
	if (id == 23) { std::lock_guard<std::mutex> lk(ps2xmenu::m); return ps2xmenu::onlinePlus() ? ps2xmenu::cfg.impactAnsage : 0; } // announcer through the game's messages
	if (id == 42) // low stimulus soft cuts: the game reports a hard camera cut (fallback 1), reads the setting (fallback 0)
	{
		if (fallback > 0) { ps2xosd::schnittMs.store(ps2xosd::jetztMs()); static int n = 0; if (n++ < 50) std::fprintf(stderr, "[ps2xgs] soft cut fade\n"); }
		std::lock_guard<std::mutex> lk(ps2xmenu::m); return ps2xmenu::cfg.weichSchnitt;
	}
	if (id == 22) return ps2xmenu::onlinePlus() ? 1 : fallback; // Online+ edition: killfeed / scoreboard tracking on
	if (id == 17) return 0; // main menu item "Online+": the game opens its own network menu now (no overlay window)
	if (id == 18) { const int c = ps2xmenu::botAnfrage.exchange(0); return c ? c : fallback; } // quick bot match
	if (id == 13 || id == 14) // Online+ events from the game: new hit / kill counter value
	{
		auto& n = id == 13 ? ps2xosd::trefferN : ps2xosd::killN;
		if (n.exchange(fallback) != fallback)
		{
			(id == 13 ? ps2xosd::trefferMs : ps2xosd::killMs).store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
			if (id == 13) ps2xstats::treffer(); else ps2xstats::kill();
			ps2xklang::spiele(id == 14);
			if (id == 14)
			{
				// multi-kill: kills within 4 s chain up; streak: kills without dying
				const long long jetzt = ps2xosd::jetztMs();
				std::string txt; int stufe = 0; long long bonusXp = 0;
				{
					std::lock_guard<std::mutex> lk(ps2xosd::am);
					ps2xosd::kette = (jetzt - ps2xosd::letzterKillMs <= 4000) ? ps2xosd::kette + 1 : 1;
					ps2xosd::letzterKillMs = jetzt; ++ps2xosd::serie;
					static const char* kKette[] = {"", "", "DOUBLE KILL", "TRIPLE KILL", "MULTI KILL", "MEGA KILL", "MONSTER KILL"};
					static const char* kSerie[] = {"KILLING SPREE", "RAMPAGE", "UNSTOPPABLE", "GODLIKE"};
					if (ps2xosd::kette >= 2) { txt = kKette[std::min(ps2xosd::kette, 6)]; stufe = std::min(ps2xosd::kette - 1, 5); bonusXp = 50LL * (ps2xosd::kette - 1); }
					if (ps2xosd::serie >= 5 && ps2xosd::serie % 5 == 0) { const int i = std::min(ps2xosd::serie / 5 - 1, 3); if (txt.empty() || i + 2 > stufe) { txt = kSerie[i]; stufe = i + 2; } bonusXp += 100LL * (i + 1); }
					if (!txt.empty()) { ps2xosd::ansText = txt; ps2xosd::ansMs = jetzt; ps2xosd::ansStufe = stufe; }
				}
				if (bonusXp > 0) ps2xstats::bonus(bonusXp);
				if (!txt.empty()) { std::fprintf(stderr, "[Online+] announcer: %s (+%lld XP)\n", txt.c_str(), bonusXp); ps2xklang::fanfare(stufe); }
			}
		}
		return fallback;
	}
	if (!ps2xmenu::active.load())
		return fallback;
	std::lock_guard<std::mutex> lk(ps2xmenu::m);
	switch (id)
	{
		case 0: return ps2xmenu::cfg.camBlur;
		case 63: return ps2xmenu::cfg.explosion;   // explosion flash and fireballs (low stimulus, GSState texture fingerprints, 5 Dec)
		case 46: return ps2xmenu::cfg.muendung;   // muzzle flash opacity (low stimulus, GSState texture fingerprint), 100 = original
		case 41: return ps2xmenu::cfg.lebensbogen;   // health arc opacity when hit (low stimulus), 100 = original
		case 40: return ps2xmenu::cfg.reizarm;   // red screen tint when hit (low stimulus), 100 = original
		case 1: return ps2xmenu::cfg.nachzieh;
		case 2: return ps2xmenu::cfg.maus ? 1 : 0;
		case 3: return ps2xmenu::cfg.mausSens;
		case 4: return ps2xmenu::cfg.mausInvert ? 1 : 0;
		case 5: return ps2xmenu::cfg.mausZielmodus ? 1 : 0;
		case 6: return ps2xmenu::cfg.zoomSens;
		case 7: return ps2xin::zoomGehalten() ? 1 : 0;
		case 8: return ps2xhot::freecam.load() ? 1 : 0;
		case 11: return ps2xmenu::cfg.nickMax;
		case 31: return ps2xmenu::cfg.unlockAll;
		case 44: return ps2xmenu::cfg.leichtPlus;   // Extended Easy (42 is answered above as the soft scene cuts)
		case 43: return ps2xmenu::cfg.fruehStimmen;
		case 32: return ps2xmenu::cfg.padModern;
		case 33: return ps2xmenu::cfg.padSens;
		case 34: return ps2xmenu::cfg.autoAim;
		case 45: return ps2xmenu::cfg.ruhigZiel;   // steady crosshair (issue #35)
		case 35: return ps2xmenu::onlinePlus() ? 0 : ps2xmenu::cfg.cheatHealth;
		case 36: return ps2xmenu::onlinePlus() ? 0 : ps2xmenu::cfg.cheatArmor;
		case 37: return ps2xmenu::onlinePlus() ? 0 : ps2xmenu::cfg.cheatAmmo;
		case 38: return ps2xmenu::cfg.fov;   // field of view, 60 = original (slider back 2 Dec, lamp stars fixed on the game side)
		case 39: return ps2xin::waffenTaste.exchange(0);
		case 12: return ps2xmenu::cfg.scope;
		case 15: return ps2xmenu::onlinePlus() ? ps2xmenu::cfg.impact : 0;
		case 16: return ps2xmenu::cfg.impactKick;
		case 21: return ps2xmenu::onlinePlus() ? ps2xmenu::cfg.impactRecoil : 0;
		default: return fallback;
	}
}
// Mouse aiming: fetch the collected relative movement. 0 = mouse not captured (menu, no focus, off).
PS2XGS_API int ps2xgs_mouse(int* dx, int* dy)
{
	const int x = ps2xin::mausDX.exchange(0), y = ps2xin::mausDY.exchange(0);
	if (!ps2xin::mausGefangen.load() || ps2xmenu::open.load())
	{
		if (dx) *dx = 0; if (dy) *dy = 0;
		return 0;
	}
	if (x != 0 || y != 0) ps2xin::mausAktivMs.store(ps2xin::jetztMs());
	if (dx) *dx = x; if (dy) *dy = y;
	return 1;
}
// Online (TS2): the game reached the network configuration -> open the server browser
PS2XGS_API void ps2xgs_online_browser()
{
	if (ps2xmenu::onlinePlus()) return;   // Online+: the server browser is a screen inside the game, no overlay window
	ps2xmenu::online::oeffnen.store(true);
}
// Text from the bridge for the game side (Online+ in-game screens): returns the length (0 = nothing)
//   1 = server list "address\tname\tplayers\tmax\tping\tpassword\n" (answering servers, best first), 2 = chosen server
PS2XGS_API int ps2xgs_text_get(int id, char* buf, int len)
{
	if (!buf || len <= 0) return 0;
	std::string t;
	if (id == 1)
	{
		std::lock_guard<std::mutex> lk(ps2xmenu::online::om);
		std::vector<ps2xmenu::online::Eintrag> v = ps2xmenu::online::liste;
		std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { if (a.antwort != b.antwort) return a.antwort; if (a.spieler != b.spieler) return a.spieler > b.spieler; return a.ping < b.ping; });
		for (const auto& e : v)
		{
			if (!e.antwort) continue;
			std::string n = e.name.empty() ? e.adresse : e.name; for (char& ch : n) if (ch == '\t' || ch == '\n') ch = ' ';
			t += e.adresse + "\t" + n.substr(0, 28) + "\t" + std::to_string(std::max(0, e.spieler)) + "\t" + std::to_string(e.max) + "\t" + std::to_string(std::max(0, e.ping)) + "\t" + (e.pw ? "1" : "0") + "\n";
		}
	}
	else if (id == 2) { std::lock_guard<std::mutex> lk(ps2xmenu::m); t = ps2xmenu::cfg.onlineServer; }
	else if (id == 5) t = ps2xmenu::koop::naechsterBefehl();   // online co-op lobby: next command of the player
	const int n = static_cast<int>(std::min<size_t>(t.size(), static_cast<size_t>(len - 1)));
	std::memcpy(buf, t.data(), static_cast<size_t>(n)); buf[n] = 0;
	return n;
}
// Online (TS2): connection status of the game side for the server browser
// Text events from the game side: 1 = killfeed line "killer\tvictim\tflags", 2 = scoreboard "name\tkills\tdeaths\tyou\n..."
// Achievement sound (6 Dec): short synthesized jingles, chosen in Audio (erfolg_klang): 1 chime, 2 retro, 3 soft
namespace ps2xklang
{
	void erfolg(int art, int vol)
	{
		if (art <= 0) return;
		std::lock_guard<std::mutex> lk(m);
		if (!st && !versucht)
		{
			versucht = true;
			if (SDL_InitSubSystem(SDL_INIT_AUDIO))
			{
				const SDL_AudioSpec sp{SDL_AUDIO_F32, 1, 48000};
				st = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sp, nullptr, nullptr);
				if (st) SDL_ResumeAudioStreamDevice(st);
			}
		}
		if (!st) return;
		const float g = std::clamp(vol, 0, 200) / 100.0f;
		std::vector<float> b;
		auto ton = [&](size_t ab, float hz, float dauer, float laut, float abkl, int form) {
			const size_t n = static_cast<size_t>(dauer * 48000.0f); if (b.size() < ab + n) b.resize(ab + n, 0.0f);
			for (size_t i = 0; i < n; ++i)
			{
				const float t = i / 48000.0f, ph = hz * t;
				float v;
				if (form == 1) v = (ph - std::floor(ph) < 0.5f ? 1.0f : -1.0f) * 0.5f;                            // square (retro)
				else v = std::sin(6.2831853f * ph) + 0.35f * std::sin(6.2831853f * ph * 2.76f) * std::exp(-t * 9.0f);   // bell
				b[ab + i] += v * laut * std::min(1.0f, t * 600.0f) * std::exp(-t * abkl);
			}
		};
		if (art == 1) { ton(0, 987.77f, 0.5f, 0.30f, 7.0f, 0); ton(5280, 1318.5f, 0.9f, 0.30f, 4.5f, 0); }                 // B5 -> E6, bell
		else if (art == 2) { const float nt[] = {523.25f, 659.25f, 783.99f, 1046.5f}; for (int k = 0; k < 4; ++k) ton(static_cast<size_t>(k) * 3360, nt[k], k == 3 ? 0.45f : 0.07f, 0.16f, k == 3 ? 6.0f : 12.0f, 1); }
		else { ton(0, 1046.5f, 0.7f, 0.18f, 6.0f, 0); }
		for (float& v : b) v = std::clamp(v * g, -1.0f, 1.0f);
		SDL_PutAudioStreamData(st, b.data(), static_cast<int>(b.size() * sizeof(float)));
		std::fprintf(stderr, "[ps2xgs] achievement sound %d: %zu samples\n", art, b.size());
	}
}
PS2XGS_API void ps2xgs_text(int id, const char* text)
{
	if (!text) return;
	if (id == 5) { ps2xmenu::koop::stand(text); return; }   // online co-op lobby state from the game side
	if (id == 8) { ps2xosd::mapmaker.store(text[0] == '1'); return; }   // the game is in the MapMaker (level 102)
	if (id == 10)   // renderer: shader preparation "done\ttotal"
	{
		const int d = std::atoi(text); const char* t = std::strchr(text, '\t'); const int g = t ? std::atoi(t + 1) : 0;
		const long long now = ps2xosd::jetztMs();
		if (ps2xshader::gesamt.load() != g || d == 0) ps2xshader::seit.store(now);
		ps2xshader::fertig.store(d); ps2xshader::gesamt.store(g); ps2xshader::zuletzt.store(now);
		return;
	}
	if (id == 11) { std::lock_guard<std::mutex> lk(ps2xshader::m); ps2xshader::hinweis = text; ps2xshader::hinweisAb = ps2xosd::jetztMs(); return; }
	if (id == 9)   // achievement unlocked: "title\tdescription\tpoints\tunlocked\ttotal"
	{
		std::vector<std::string> f; std::string t(text); size_t p = 0;
		while (f.size() < 5) { const size_t q = t.find('\t', p); f.push_back(t.substr(p, q == std::string::npos ? std::string::npos : q - p)); if (q == std::string::npos) break; p = q + 1; }
		while (f.size() < 5) f.push_back("0");
		std::lock_guard<std::mutex> lk(ps2xerfolg::m);
		if (ps2xerfolg::warte.size() < 64) ps2xerfolg::warte.push_back({f[0], f[1], std::atoi(f[2].c_str()), std::atoi(f[3].c_str()), std::atoi(f[4].c_str())});
		std::fprintf(stderr, "[ps2xgs] achievement popup queued: %s\n", f[0].c_str());
		return;
	}
	if (id == 7)   // the game shows a frontend screen: on an ultrawide window ("fill the window") menus are shown at 16:9 with bars
	{
		const bool fe = text[0] == '1';
		if (EmuConfig.GS.AspectRatio == AspectRatioType::Stretch)
		{
			const bool breit = s_wi.surface_width && s_wi.surface_height && static_cast<u64>(s_wi.surface_width) * 9u * 100u > static_cast<u64>(s_wi.surface_height) * 16u * 103u;
			EmuConfig.CurrentAspectRatio = (fe && breit) ? AspectRatioType::R16_9 : AspectRatioType::Stretch;
		}
		return;
	}
	std::lock_guard<std::mutex> lk(ps2xfeed::m);
	if (id == 1)
	{
		const std::string t(text); const size_t a = t.find('\t'), b = a == std::string::npos ? a : t.find('\t', a + 1);
		if (b == std::string::npos) return;
		ps2xfeed::zeilen.push_back({t.substr(0, a), t.substr(a + 1, b - a - 1), std::atoi(t.c_str() + b + 1), ps2xosd::jetztMs()});
		if (ps2xfeed::zeilen.size() > 6) ps2xfeed::zeilen.erase(ps2xfeed::zeilen.begin());
	}
	else if (id == 3)   // Online+ profile from the server: "xp\tkills\thits"
	{
		long long x = 0, k = 0, h = 0;
		if (std::sscanf(text, "%lld\t%lld\t%lld", &x, &k, &h) == 3) { ps2xfeed::m.unlock(); ps2xstats::abgleich(x, k, h); ps2xfeed::m.lock(); }
	}
	else if (id == 4)   // Online+ in-game server browser: server chosen -> remember it like the overlay browser does
	{
		ps2xfeed::m.unlock();
		{ std::lock_guard<std::mutex> lk(ps2xmenu::m); ps2xmenu::cfg.onlineServer = text; }
		ps2xmenu::save();
		ps2xfeed::m.lock();
	}
	else if (id == 6) ps2xfeed::info = text;
	else if (id == 2) { ps2xfeed::tafel = text; if (*text) ps2xfeed::tafelMs.store(ps2xosd::jetztMs()); else ps2xfeed::tafelMs.store(0); }
}
PS2XGS_API void ps2xgs_online_status(const char* text)
{
	std::lock_guard<std::mutex> lk(ps2xmenu::online::om);
	ps2xmenu::online::spielStatus = text ? text : "";
}
// Game menu open? The port then pauses the game (EE) at the next VBlank.
PS2XGS_API int ps2xgs_menu_open()
{
	return ps2xmenu::open.load() ? 1 : 0;
}
// Vibration from the game: small motor (on/off) and large motor (0..255), as on the DualShock 2
PS2XGS_API void ps2xgs_rumble(int small_on, int large)
{
	const u32 lo = small_on ? 0xFFFFu : 0u;
	const u32 hi = static_cast<u32>(std::clamp(large, 0, 255)) * 257u;
	ps2xin::rumble.store(lo | (hi << 16));
}

PS2XGS_API void ps2xgs_stop()
{
	ps2xspuT::halt();
	Host::RequestVMShutdown(false, false, false);
	GSRunner::StopPlatformMessagePump();
	if (s_ps2x_cpu_thread.joinable())
		s_ps2x_cpu_thread.join();
	if (s_ps2x_pump_thread.joinable())
		s_ps2x_pump_thread.join();
	GSRunner::DestroyPlatformWindow();
}
