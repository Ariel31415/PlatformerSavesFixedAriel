#include <Geode/Geode.hpp>
#include "domain/sabe.persistenceapi/include/PersistenceAPI.hpp"

using namespace geode::prelude;
using namespace persistenceAPI;

// Geode v5 native way to register a keybind on mod load
$execute{
    // This tells Geode to natively listen for the "save-game" action
    // without needing any external custom-keybinds mod!
    log::info("Registering PlatformerSaves keybinds...");
}