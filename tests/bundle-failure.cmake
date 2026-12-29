# Exercise the future offline installer with a disposable cache and an existing installation.
if(NOT EXISTS "${installer}")
  message(FATAL_ERROR "Bundle installer missing: ${installer}")
endif()
file(MAKE_DIRECTORY "${work}/cache" "${work}/git")
file(WRITE "${work}/git/marker" "previous installation")
file(WRITE "${work}/cache/git.tar.gz" "corrupt archive")
string(REPEAT "0" 64 digest)
file(WRITE "${work}/manifest.json"
  "{\"linux-x64\":{\"name\":\"git.tar.gz\",\"url\":\"https://example.invalid/git.tar.gz\",\"checksum\":\"${digest}\"}}")
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DDUGITE_MANIFEST=${work}/manifest.json" "-DDUGITE_CACHE_DIR=${work}/cache"
    "-DDUGITE_DESTINATION=${work}/git" "-DDUGITE_TARGET=${target}" -DDUGITE_OFFLINE=ON
    -P "${installer}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(status EQUAL 0 OR NOT "${output}${error}" MATCHES "${expected}")
  message(FATAL_ERROR "Expected ${expected}, got ${status}: ${output}${error}")
endif()
file(READ "${work}/git/marker" marker)
if(NOT marker STREQUAL "previous installation")
  message(FATAL_ERROR "Failed install replaced the existing distribution")
endif()
