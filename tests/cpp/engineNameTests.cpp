// The engine's name in the "format" of its files.

#include "foundation/core/engineName.h"
#include "testing.h"

TEST_CASE(engine_name_formats_are_known) {
  CHECK(EngineName::isFormat("keep-scene", "scene"));
  CHECK(!EngineName::isFormat("keep-material", "scene"));
  CHECK(!EngineName::isFormat("keep-scene2", "scene"));
  CHECK(!EngineName::isFormat("other-scene", "scene"));
  CHECK(!EngineName::isFormat("scene", "scene"));
  CHECK(!EngineName::isFormat("keep-", "scene"));
  CHECK(!EngineName::isFormat("", "scene"));
}
