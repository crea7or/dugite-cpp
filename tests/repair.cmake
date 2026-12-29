cmake_minimum_required(VERSION 3.21)
# Use a tiny synthetic distribution, independent of the real installation.
file(MAKE_DIRECTORY "${work}/source/bin" "${work}/source/etc" "${work}/cache")
file(WRITE "${work}/source/bin/git" "fixture")
file(WRITE "${work}/source/etc/gitconfig" "packaged config")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${work}/cache/git.tar.gz" bin etc
  WORKING_DIRECTORY "${work}/source" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${work}/cache/git.tar.gz" digest)
file(WRITE "${work}/manifest.json"
  "{\"linux-x64\":{\"name\":\"git.tar.gz\",\"url\":\"https://example.invalid/git.tar.gz\",\"checksum\":\"${digest}\"}}")
function(stage)
  execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DDUGITE_MANIFEST=${work}/manifest.json" "-DDUGITE_CACHE_DIR=${work}/cache"
    "-DDUGITE_DESTINATION=${work}/git" -DDUGITE_TARGET=linux-x64 -DDUGITE_OFFLINE=ON
    -P "${installer}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
stage()
file(READ "${work}/git/etc/gitconfig" before)
if(NOT before STREQUAL "packaged config")
  message(FATAL_ERROR "Initial install did not contain the expected config")
endif()
file(REMOVE "${work}/git/etc/gitconfig")
if(EXISTS "${work}/git/etc/gitconfig")
  message(FATAL_ERROR "Could not remove the test configuration")
endif()
stage()
file(READ "${work}/git/bin/git" binary)
if(NOT binary STREQUAL "fixture")
  message(FATAL_ERROR "Repaired distribution has the wrong Git binary")
endif()
file(READ "${work}/git/etc/gitconfig" config)
if(NOT config STREQUAL "packaged config")
  message(FATAL_ERROR "Missing Git config was not restored")
endif()
