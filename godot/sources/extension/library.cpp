#include "library.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <pc_assert.h>
#include <pitaya.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>

#ifdef IOS_ENABLED
#include <CoreFoundation/CoreFoundation.h>
#elif defined(MACOS_ENABLED)
#include <dlfcn.h>
#elif defined(WINDOWS_ENABLED)
#include <windows.h>
#endif

using namespace godot;

namespace {

struct LogLine {
	int level;
	std::string text;
};

// The lines wait for the next poll() of a client. With no poll(), the oldest ones go away.
constexpr size_t MAX_LOG_LINES = 1000;
// A thread of libpitaya can still write at the end of the process: these two are never destroyed.
std::mutex &log_mutex = *new std::mutex;
std::deque<LogLine> &log_lines = *new std::deque<LogLine>;
// The one of the game. A static Callable would live longer than the engine.
Callable *log_function = nullptr;

std::mutex &start_mutex = *new std::mutex;
bool is_started = false;

void add_log_line(int p_level, std::string &&p_text) {
	std::lock_guard<std::mutex> lock(log_mutex);
	if (log_lines.size() == MAX_LOG_LINES) {
		log_lines.pop_front();
	}
	log_lines.push_back({ p_level, std::move(p_text) });
}

// These two also run on the thread of libpitaya, so they call nothing of Godot.
void write_log(int p_level, const char *p_format, ...) {
	if (p_level < pc_lib_get_default_log_level()) {
		return;
	}
	va_list arguments;
	va_start(arguments, p_format);
	va_list again;
	va_copy(again, arguments);
	const int size = vsnprintf(nullptr, 0, p_format, arguments);
	va_end(arguments);
	std::string text(size > 0 ? size_t(size) : 0, '\0');
	if (size > 0) {
		vsnprintf(&text[0], size_t(size) + 1, p_format, again);
	}
	va_end(again);
	add_log_line(p_level, std::move(text));
}

void write_assert(const char *p_expression, const char *p_file, int p_line) {
	add_log_line(PC_LOG_ERROR, std::string(p_file) + ":" + std::to_string(p_line) + " Failed assertion " + p_expression);
}

#ifdef IOS_ENABLED
String read_info(CFStringRef p_key) {
	char text[256] = "";
	const CFTypeRef value = CFBundleGetValueForInfoDictionaryKey(CFBundleGetMainBundle(), p_key);
	if (value != nullptr && CFGetTypeID(value) == CFStringGetTypeID()) {
		CFStringGetCString(CFStringRef(value), text, sizeof(text), kCFStringEncodingUTF8);
	}
	return String::utf8(text);
}
#endif

// The same values as the client for Unity: the version and the build number of the app, and "1" on a computer.
void read_app(String &r_platform, String &r_build_number, String &r_version) {
	const String system = OS::get_singleton()->get_name();
	r_platform = system == "macOS" ? String("mac") : system.to_lower();
	r_build_number = "1";
	r_version = ProjectSettings::get_singleton()->get_setting("application/config/version", "");
#ifdef IOS_ENABLED
	r_build_number = read_info(kCFBundleVersionKey);
	r_version = read_info(CFSTR("CFBundleShortVersionString"));
#endif
#ifdef ANDROID_ENABLED
	Object *runtime = Engine::get_singleton()->get_singleton("AndroidRuntime");
	ERR_FAIL_NULL(runtime);
	Variant context = runtime->call("getApplicationContext");
	Variant manager = context.call("getPackageManager");
	// The object lives as long as this Variant.
	const Variant package = manager.call("getPackageInfo", context.call("getPackageName"), 0);
	const Object *info = package;
	ERR_FAIL_NULL(info);
	r_build_number = String::num_int64(info->get("versionCode"));
	r_version = info->get("versionName");
#endif
}

// A search for an address ends on a thread of its own, also after the client and the engine: so the system keeps this library in the memory. On Android and Linux,
// the linker does it (SConstruct). On iOS, the library is a part of the app.
void stay_in_memory() {
#ifdef MACOS_ENABLED
	Dl_info info;
	if (dladdr(&is_started, &info) != 0) {
		dlopen(info.dli_fname, RTLD_LAZY | RTLD_NODELETE);
	}
#elif defined(WINDOWS_ENABLED)
	HMODULE module;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&is_started), &module);
#endif
}

} // namespace

void library::start() {
	std::lock_guard<std::mutex> lock(start_mutex);
	if (is_started) {
		return;
	}
	is_started = true;
	stay_in_memory();
	String platform;
	String build_number;
	String version;
	read_app(platform, build_number, version);
	pc_lib_set_default_log_level(PC_LOG_DISABLE);
	update_assert(write_assert);
	pc_lib_init(write_log, nullptr, nullptr, nullptr, { platform.utf8().get_data(), build_number.utf8().get_data(), version.utf8().get_data() });
}

void library::update_client_info(const String &p_platform, const String &p_build_number, const String &p_version) {
	start();
	pc_update_client_info({ p_platform.utf8().get_data(), p_build_number.utf8().get_data(), p_version.utf8().get_data() });
}

void library::set_log_level(int p_level) {
	start();
	pc_lib_set_default_log_level(p_level);
}

void library::set_log_function(const Callable &p_function) {
	std::lock_guard<std::mutex> lock(log_mutex);
	if (log_function == nullptr) {
		log_function = memnew(Callable);
	}
	*log_function = p_function;
}

void library::deliver_log() {
	std::deque<LogLine> lines;
	Callable function;
	{
		std::lock_guard<std::mutex> lock(log_mutex);
		lines.swap(log_lines);
		if (log_function != nullptr) {
			function = *log_function;
		}
	}
	for (const LogLine &line : lines) {
		const String text = String::utf8(line.text.data(), int64_t(line.text.size()));
		if (function.is_valid()) {
			function.call(line.level, text);
		} else if (line.level >= PC_LOG_ERROR) {
			UtilityFunctions::push_error("Pitaya: ", text);
		} else if (line.level == PC_LOG_WARN) {
			UtilityFunctions::push_warning("Pitaya: ", text);
		} else {
			UtilityFunctions::print("Pitaya: ", text);
		}
	}
}

void library::stop() {
	std::lock_guard<std::mutex> lock(log_mutex);
	if (log_function != nullptr) {
		memdelete(log_function);
		log_function = nullptr;
	}
}
