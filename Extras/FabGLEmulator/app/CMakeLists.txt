# FabGL Emulator - the app bundle (launcher, monitor, speaker, keyboard, mouse, serial console)

set(APP_NAME "FabGL Emulator")

add_executable(FabGLEmulatorApp MACOSX_BUNDLE main.mm)
target_include_directories(FabGLEmulatorApp PRIVATE "${EMU_DIR}/common")
target_compile_options(FabGLEmulatorApp PRIVATE -fobjc-arc -Wall -Wno-unused-parameter)
target_link_libraries(FabGLEmulatorApp PRIVATE
  "-framework Cocoa" "-framework QuartzCore" "-framework AudioToolbox" "-framework Carbon" "-framework UniformTypeIdentifiers")
set_target_properties(FabGLEmulatorApp PROPERTIES
  OUTPUT_NAME "${APP_NAME}"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  MACOSX_BUNDLE_BUNDLE_NAME "${APP_NAME}"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.fabglib.emulator"
  MACOSX_BUNDLE_BUNDLE_VERSION "2.0"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "2.0"
  MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2019-2026 Fabrizio Di Vittorio")

set(APP_CONTENTS "${CMAKE_BINARY_DIR}/${APP_NAME}.app/Contents")

# boards (one executable per example) and their README + screenshots
foreach(example ${EMU_EXAMPLES})
  get_filename_component(name "${example}" NAME)
  add_dependencies(FabGLEmulatorApp "example_${name}")
  add_custom_command(TARGET FabGLEmulatorApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${APP_CONTENTS}/MacOS/boards" "${APP_CONTENTS}/Resources/examples/${example}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:example_${name}>" "${APP_CONTENTS}/MacOS/boards/${name}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FABGL_ROOT}/examples/${example}/README.md" "${APP_CONTENTS}/Resources/examples/${example}/README.md"
    VERBATIM)
  if(IS_DIRECTORY "${FABGL_ROOT}/examples/${example}/screenshots")
    add_custom_command(TARGET FabGLEmulatorApp POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${FABGL_ROOT}/examples/${example}/screenshots" "${APP_CONTENTS}/Resources/examples/${example}/screenshots"
      VERBATIM)
  endif()
endforeach()
