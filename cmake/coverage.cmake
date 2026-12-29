# Run from the checkout with cmake -P cmake/coverage.cmake.
cmake_minimum_required(VERSION 3.21)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT build)
  set(build "${root}/build/coverage")
endif()
get_filename_component(build "${build}" ABSOLUTE)
find_program(profdata llvm-profdata REQUIRED)
find_program(cov llvm-cov REQUIRED)
if(WIN32)
  set(generator -T ClangCL)
  set(tests dugite_tests.exe)
  set(ENV{CXXFLAGS} "/clang:-fprofile-instr-generate /clang:-fcoverage-mapping")
else()
  find_program(clangxx clang++ REQUIRED)
  set(generator -G "Unix Makefiles" "-DCMAKE_CXX_COMPILER=${clangxx}")
  set(tests dugite_tests)
  set(ENV{CXXFLAGS} "-fprofile-instr-generate -fcoverage-mapping")
endif()

function(run)
  execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${CMAKE_COMMAND}" -S . -B "${build}" ${generator} -DCMAKE_BUILD_TYPE=Debug
    -DBUILD_TESTING=ON -DDUGITE_BUNDLE=ON)
run("${CMAKE_COMMAND}" --build "${build}" --config Debug --parallel 3)

# Isolate each run, including the processes started by parallel CTest workers.
string(RANDOM LENGTH 12 id)
set(raw "${build}/profiles/${id}")
file(MAKE_DIRECTORY "${raw}")
set(ENV{LLVM_PROFILE_FILE} "${raw}/%m-%p.profraw")
run("${CMAKE_CTEST_COMMAND}" --test-dir "${build}" -C Debug --no-tests=error --output-on-failure -j 3)
run("${profdata}" merge -sparse "${raw}" -o "${build}/coverage.profdata")

# The test driver links every library module. Use its coverage map once, with
# merged counts from the suite, including the separately linked consumer.
set(objects "${build}/bin-Debug/${tests}" "-instr-profile=${build}/coverage.profdata")
set(sources "${root}/src" "${root}/include/dugite")
execute_process(COMMAND "${cov}" report ${objects} ${sources} WORKING_DIRECTORY "${root}"
  OUTPUT_VARIABLE report COMMAND_ERROR_IS_FATAL ANY)
if(NOT report MATCHES "TOTAL +[1-9]")
  message(FATAL_ERROR "No library coverage data found")
endif()
message("${report}")
file(WRITE "${build}/coverage.txt" "${report}")
if(DEFINED ENV{GITHUB_STEP_SUMMARY})
  file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" "### Library coverage\n\n```text\n${report}\n```\n")
endif()
run("${cov}" show ${objects} -format=html "-output-dir=${build}/html" -show-branches=count ${sources})
