cmake_minimum_required(VERSION 3.30)

configure_file("${PROJECT_SOURCE_DIR}/doc/Audio.md"
  "${CMAKE_CURRENT_BINARY_DIR}/audio-codec-licenses.txt" COPYONLY)

configure_file("${PROJECT_SOURCE_DIR}/third_party/ruby/cmake/ENCODINGS_LICENSES.txt"
  "${CMAKE_CURRENT_BINARY_DIR}/ruby-encoding-licenses.txt" COPYONLY)

if(NOT EMSCRIPTEN)
  foreach(notice IN ITEMS
      LICENSE
      third_party/abseil-cpp/LICENSE
      third_party/spirv-tools/LICENSE
      third_party/spirv-headers/LICENSE
      third_party/spirv-headers/LICENSES/CC-BY-4.0.txt
      third_party/spirv-headers/LICENSES/MIT.txt
      third_party/vulkan-headers/LICENSE.md
      third_party/vulkan-headers/LICENSES/Apache-2.0.txt
      third_party/vulkan-headers/LICENSES/MIT.txt
      third_party/vulkan-utility-libraries/LICENSE.md
      third_party/vulkan-utility-libraries/LICENSES/Apache-2.0.txt
      third_party/vulkan-utility-libraries/LICENSES/CC-BY-4.0.txt
      third_party/renderdoc/LICENSE.md)
    configure_file("${PROJECT_SOURCE_DIR}/third_party/dawn/${notice}"
      "${CMAKE_CURRENT_BINARY_DIR}/dawn-licenses/${notice}" COPYONLY)
  endforeach()
endif()

# Android has no executable of its own: the APK's Java side loads a shared
# library and looks up `SDL_main` in it, which `SDL_main_impl.h` defines for a
# callback-loop app (`SDL_MAIN_USE_CALLBACKS` in app.cc).  So the same source
# becomes `libmain.so` there and `Game.exe` everywhere else.
if(ANDROID)
  add_library(Game SHARED app.cc)
  set_target_properties(Game PROPERTIES OUTPUT_NAME main)
else()
  add_executable(Game app.cc)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  # SDL_main supplies WinMain for the GUI subsystem; allocate a console only
  # when the game's startup options request one.
  set_target_properties(Game PROPERTIES WIN32_EXECUTABLE TRUE)
  target_sources(Game PUBLIC resources/app.rc)
  target_sources(Game PUBLIC platform/win32.cc)
  target_sources(Game PUBLIC platform/crash_handler.cc)
  if(URGE_WIN7_COMPAT)
    target_sources(Game PUBLIC platform/win7_compat.cc)
  endif()
endif()

if(ANDROID)
  target_sources(Game PUBLIC platform/android.cc)
endif()

target_link_libraries(Game PUBLIC urge-core urge-binding)

# Static libraries can pull in entire translation units for a single symbol.
# Discard unreachable functions and data while retaining debug builds as-is.
set(_urge_optimized "$<CONFIG:Release,RelWithDebInfo,MinSizeRel>")
if(MSVC)
  target_link_options(Game PRIVATE "$<${_urge_optimized}:/OPT:REF;/INCREMENTAL:NO>")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  # Strip symbol tables while retaining Mach-O unwind information.
  target_link_options(Game PRIVATE
    "$<${_urge_optimized}:LINKER:-dead_strip,-no_exported_symbols,-S,-x>")
elseif(EMSCRIPTEN)
  # Preserve function names for browser stacks without embedding DWARF.
  target_link_options(Game PRIVATE "$<$<CONFIG:RelWithDebInfo>:-g0;--profiling-funcs>")
elseif(ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_options(Game PRIVATE "$<${_urge_optimized}:LINKER:--gc-sections>")
  if(ANDROID)
    # libmain.so otherwise exports every dependency, rooting even unused
    # code. SDLActivity looks up SDL_main by name in this library.
    set(_urge_exports "${CMAKE_CURRENT_SOURCE_DIR}/platform/android.exports")
    target_link_options(Game PRIVATE
      "$<${_urge_optimized}:LINKER:--version-script=${_urge_exports}>")
    set_property(TARGET Game APPEND PROPERTY LINK_DEPENDS "${_urge_exports}")
  endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID
   AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # Ship the C++ runtime with Game instead of requiring the build machine's
  # GLIBCXX version. glibc and graphics/audio drivers remain system libraries;
  # CI selects its dependency linkage and glibc baseline in the workflow.
  target_link_options(Game PRIVATE -static-libstdc++ -static-libgcc)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(_urge_icon_header "${CMAKE_CURRENT_BINARY_DIR}/generated/urge_icon.h")
  add_custom_command(OUTPUT "${_urge_icon_header}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/build-icon.py"
      header "${CMAKE_CURRENT_SOURCE_DIR}/resources/urge_favicon_512.png" "${_urge_icon_header}"
    DEPENDS platform/macos/build-icon.py resources/urge_favicon_512.png
    VERBATIM)
  target_sources(Game PRIVATE platform/macos/native_app.mm "${_urge_icon_header}")
  target_include_directories(Game PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  target_compile_options(Game PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
  find_library(URGE_APPKIT_FRAMEWORK AppKit REQUIRED)
  target_link_libraries(Game PRIVATE "${URGE_APPKIT_FRAMEWORK}")
endif()

# ---------------------------------------------------------------------------
# The Android packaging step.
#
# The native side is built here, by the preset, and Gradle only packages what
# this build produced.  Both libraries have to reach jniLibs: SDL3 because its
# `JNI_OnLoad` is what registers the native methods SDLActivity calls, and
# libmain.so because that is where `SDL_main` lives.
# ---------------------------------------------------------------------------
if(ANDROID)
  set(URGE_ANDROID_PROJECT "${PROJECT_SOURCE_DIR}/android" CACHE PATH
    "Gradle project that packages the Android build")
  set(_urge_jnilibs
    "${URGE_ANDROID_PROJECT}/app/src/main/jniLibs/${ANDROID_ABI}")

  # A RelWithDebInfo build carries its debug info, and a hundred megabytes of
  # DWARF in a shared library is a download nobody wants.  The copy that goes
  # into the APK is stripped; the one in the build tree keeps everything, so a
  # native crash can still be read.
  get_filename_component(_urge_toolchain_bin "${CMAKE_C_COMPILER}" DIRECTORY)
  find_program(URGE_LLVM_STRIP NAMES llvm-strip llvm-strip.exe
    HINTS "${_urge_toolchain_bin}")
  if(NOT URGE_LLVM_STRIP)
    message(WARNING
      "URGE: llvm-strip was not found next to the compiler; the APK will "
      "carry unstripped libraries.")
  endif()

  add_custom_command(TARGET Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_urge_jnilibs}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:Game>" "${_urge_jnilibs}/libmain.so"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3-shared>" "${_urge_jnilibs}/libSDL3.so"
    COMMAND ${URGE_LLVM_STRIP} --strip-unneeded
            "${_urge_jnilibs}/libmain.so" "${_urge_jnilibs}/libSDL3.so"
    COMMENT "URGE: copying the Android libraries into ${_urge_jnilibs}"
    VERBATIM)
endif()

# On the web the engine's network backend is the browser's own.  The WebSocket
# library is opt-in and has to reach the final link, which is here rather than
# in the static core library.
if(EMSCRIPTEN AND URGE_ENABLE_NETWORK)
  target_link_options(Game PUBLIC "-sFETCH=1")
  target_link_libraries(Game PUBLIC "-lwebsocket.js")
endif()

# ---------------------------------------------------------------------------
# The web build.
#
# The frame loop is SDL's callback loop here, exactly as it is on the desktop:
# `SDL_AppIterate` is called once per animation frame, and the frame runs on a
# Ruby Fiber that hands the thread back to it at the end.  Nothing waits for an
# animation frame -- the tick already is one -- so the module never suspends
# itself to go looking for the next one.
#
# Asyncify handles the browser clipboard, deferred asset downloads, and the
# interpreter's conservative collector. It finds objects held by C frames via
# `emscripten_scan_stack` / `emscripten_scan_registers` -- both of them
# Asyncify operations.  `ASYNCIFY_STACK_SIZE` is the buffer the unwound frames
# are saved into, and the Ruby VM's own frames are wide, so the 4 KiB default is
# far too small.
#
# The game is not packed into the module.  A game is tens or hundreds of
# megabytes and `--preload-file` would make the page wait for all of it before
# the first frame, so instead the directory is published beside the module as
# `assets/` and indexed by `build_mapping.py`:
#
#     <game dir>  --build_mapping.py-->  async_mapping.js
#     <game dir>  --copy------------->   assets/
#
# `urge-helper.js` reads that index, and `core/system/filesystem.cc` asks it
# for the real name of every file before opening it -- which is what gives the
# browser the directory enumeration (and so the case-insensitive, extension
# optional names) that RGSS expects.  Files marked `preload` are fetched before
# the game starts; the rest are fetched the first time they are asked for.
#
# `URGE_WEB_EMBED_ASSETS` goes back to a single `Game.data`, for a build that
# has to be one file.  The index is still generated, and the bridge notices the
# files are already in the filesystem.
# ---------------------------------------------------------------------------
if(EMSCRIPTEN)
  set(URGE_WEB_ASSETS "" CACHE PATH
    "Game directory served beside the module as assets/ (contents land at /)")
  set(URGE_WEB_PRELOAD "*.ini,*.acs,*.rgssad,*.rgss2a,*.rgss3a,Data/Scripts.*" CACHE STRING
    "Glob patterns the web build loads before the first frame")
  option(URGE_WEB_EMBED_ASSETS
    "Pack the game into Game.data instead of loading it on demand" OFF)

  target_link_options(Game PRIVATE
    "-sASYNCIFY"
    "-sASYNCIFY_STACK_SIZE=4194304"
    # The asset bridge blocks the engine on a download; Asyncify has to know the
    # import can sleep, or the wait would be a busy loop that never yields.
    # Clipboard promises use EM_ASYNC_JS, which marks its own imports.
    "-sASYNCIFY_IMPORTS=emjs_load_file_async"
    "-sSTACK_SIZE=16777216"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sINITIAL_MEMORY=67108864"
    # The filesystem is only reached from JavaScript here -- the bridge writes
    # the files in -- and the linker cannot see a use it never compiles.
    "-sFORCE_FILESYSTEM=1"
    # No `-fexceptions` / `-sDISABLE_EXCEPTION_CATCHING=0` here: the engine has
    # no C++ `try`/`throw` left, so there is no handler for the linker to emit
    # an `invoke_*` wrapper around.  CRuby's `longjmp` is a separate mechanism
    # and still works, see the Emscripten block in the top level CMakeLists.
    "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/urge_index.html")

  # The shell page and the runtime glue are inputs to the link, not sources, so
  # nothing would notice them changing: `--shell-file` is an argument of the
  # link command and ninja does not read inside it.  `LINK_DEPENDS` is the
  # CMake way of saying "relink when this file changes", and the glue needs it
  # too because it is only copied by the POST_BUILD step below.
  set_property(TARGET Game APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/urge_index.html"
    "${CMAKE_CURRENT_SOURCE_DIR}/urge-helper.js")

  add_custom_command(TARGET Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/urge-helper.js"
            "${CMAKE_CURRENT_BINARY_DIR}/urge-helper.js"
    COMMENT "URGE: copying the web runtime glue")

  set(URGE_WEB_MAPPING "${CMAKE_CURRENT_BINARY_DIR}/async_mapping.js")

  if(URGE_WEB_ASSETS)
    if(NOT IS_DIRECTORY "${URGE_WEB_ASSETS}")
      message(FATAL_ERROR
        "URGE_WEB_ASSETS is '${URGE_WEB_ASSETS}', which is not a directory.")
    endif()

    find_program(URGE_PYTHON NAMES python python3 py)
    if(NOT URGE_PYTHON)
      message(FATAL_ERROR
        "The web build indexes its assets with app/build_mapping.py, which "
        "needs a Python interpreter on PATH.")
    endif()

    # Re-run on every build: the input is a whole directory, which CMake
    # cannot watch.  The script rewrites the file only when its content
    # changed, so a build that touched nothing still touches nothing.
    add_custom_target(GameWebAssets ALL
      COMMAND "${URGE_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/build_mapping.py"
              --input "${URGE_WEB_ASSETS}"
              --output "${URGE_WEB_MAPPING}"
              --preload "${URGE_WEB_PRELOAD}"
      COMMENT "URGE: indexing '${URGE_WEB_ASSETS}' for the web build"
      VERBATIM)
    add_dependencies(Game GameWebAssets)

    if(URGE_WEB_EMBED_ASSETS)
      target_link_options(Game PRIVATE "--preload-file=${URGE_WEB_ASSETS}@/")
    else()
      add_custom_command(TARGET Game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                "${URGE_WEB_ASSETS}" "${CMAKE_CURRENT_BINARY_DIR}/assets"
        COMMENT "URGE: publishing the game directory beside the module")
    endif()

    message(STATUS "URGE: web assets from '${URGE_WEB_ASSETS}'")
  else()
    file(WRITE "${URGE_WEB_MAPPING}" "const asyncMappingData = {};\n")
  endif()

  set_target_properties(Game PROPERTIES SUFFIX ".html")
endif()
