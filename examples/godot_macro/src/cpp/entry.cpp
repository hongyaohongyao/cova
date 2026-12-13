#include <Player.hpp>
#include <godot_cpp/godot.hpp>

static void initialize(godot::ModuleInitializationLevel level) {
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE)
        godot::ClassDB::register_class<godot::Player>();
}

extern "C" GDExtensionBool GDE_EXPORT cova_init(
    GDExtensionInterfaceGetProcAddress api, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization) {
    godot::GDExtensionBinding::InitObject init(api, library, initialization);
    init.register_initializer(initialize);
    init.register_terminator([](godot::ModuleInitializationLevel) {});
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
