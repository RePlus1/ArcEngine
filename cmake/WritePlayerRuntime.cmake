# ArcCore receives this same PROJECT_VERSION from the build graph.
# Reject stale build metadata before stamping the runtime.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../vcpkg.json" MANIFEST)
string(JSON MANIFEST_VERSION GET "${MANIFEST}" version-semver)
if(NOT ENGINE_VERSION OR NOT ENGINE_VERSION STREQUAL MANIFEST_VERSION)
    message(FATAL_ERROR "ArcEngine version mismatch: build=${ENGINE_VERSION}, manifest=${MANIFEST_VERSION}")
endif()
file(SHA256 "${PLAYER}" PLAYER_SHA256)
file(WRITE "${OUTPUT}"
    "{\n  \"formatVersion\": 1,\n  \"configuration\": \"${CONFIG}\",\n  \"architecture\": \"x64\",\n  \"subsystem\": \"windows\",\n  \"engineVersion\": \"${ENGINE_VERSION}\",\n  \"playerSha256\": \"${PLAYER_SHA256}\"\n}\n")
