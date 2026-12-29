#include "moengine/script/script_component.h"

namespace moengine {

void RegisterScriptComponent(ComponentRegistry& components) {
  components.types()
      .Struct<ScriptEntry>("ScriptEntry")
      .Doc("A script, with values for its properties.")
      .Field("script", &ScriptEntry::script)
      .Asset("Script")
      .Field("properties", &ScriptEntry::properties)
      .Doc("Values by name. Properties that are missing have their default.");
  components.Component<Script>("Script")
      .Doc("Gives behavior to an entity.")
      .Field("scripts", &Script::scripts)
      .Doc(
          "Run in this order. Changes to `properties` have no effect on "
          "scripts that already run.");
}

}  // namespace moengine
