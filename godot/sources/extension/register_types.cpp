#include "library.h"
#include "pitaya_client.h"
#include "pitaya_error.h"

#include <godot_cpp/godot.hpp>

using namespace godot;

static void initialize(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_ABSTRACT_CLASS(PitayaError);
		GDREGISTER_ABSTRACT_CLASS(PitayaNetworkError);
		GDREGISTER_CLASS(PitayaClient);
	}
}

static void uninitialize(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		PitayaClient::stop();
		library::stop();
	}
}

extern "C" GDExtensionBool GDE_EXPORT pitaya_init(GDExtensionInterfaceGetProcAddress p_get_proc_address, GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
	GDExtensionBinding::InitObject binding(p_get_proc_address, p_library, r_initialization);
	binding.register_initializer(initialize);
	binding.register_terminator(uninitialize);
	binding.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return binding.init();
}
