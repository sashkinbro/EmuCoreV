add_library(
  patch
  STATIC
  include/patch/patch.h
  include/patch/title_fixes.h
  include/patch/instructions.h
  include/patch/util.h
  include/patch/vitagrafix.h
  src/patch.cpp
  src/instructions.cpp
  src/util.cpp
  src/vitagrafix.cpp
)

target_include_directories(patch PUBLIC include)
target_link_libraries(patch PRIVATE util)
