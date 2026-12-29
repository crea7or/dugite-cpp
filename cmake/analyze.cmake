# Run from any directory. Specify -DTIDY=/path/to/clang-tidy if needed.
find_program(TIDY NAMES clang-tidy REQUIRED)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(generated "${root}/build/analysis")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${root}" -B "${generated}"
                -DBUILD_TESTING=OFF -DDUGITE_BUNDLE=OFF COMMAND_ERROR_IS_FATAL ANY)
set(flags -std=c++20 -Iinclude "-I${generated}/include" -fexceptions -fcxx-exceptions)
if(WIN32)
  set(backend src/process_win32.cpp)
else()
  set(backend src/process_posix.cpp)
endif()

function(scan)
  execute_process(COMMAND "${TIDY}" "--warnings-as-errors=*" ${ARGN} -- ${flags}
                  WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

execute_process(COMMAND "${TIDY}" --version COMMAND_ERROR_IS_FATAL ANY)
if(TESTS_ONLY)
  file(GLOB_RECURSE tests RELATIVE "${root}" "${root}/tests/*.cpp")
  scan(${tests})
else()
  if(NOT WIN32)
    scan(src/process_posix.cpp)
    list(APPEND flags -DDUGITE_SPAWN_CHDIR)
  endif()
  scan(src/environment.cpp src/process.cpp ${backend} src/execution.cpp
       src/errors.cpp src/encoding.cpp examples/main.cpp)
  list(APPEND flags -x c++-header)
  scan(include/dugite/dugite.hpp "${generated}/include/dugite/version.hpp" src/detail.hpp src/process_internal.hpp)
endif()
