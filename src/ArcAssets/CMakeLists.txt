add_library(ArcAssets STATIC
    Model.cpp
    Asset.cpp
    AssetCache.cpp
    AssetDatabaseSerializer.cpp
    AssetFileOperations.cpp
    AssetImporter.cpp
    AssetImportQueue.cpp
    AssetImportService.cpp
    AssetMetadataSerializer.cpp
    AssetRegistry.cpp
    AssetResolver.cpp
    AssetScanner.cpp
)

add_library(Arc::Assets ALIAS ArcAssets)

# Header-only parser is supplied by the existing vcpkg installation.
find_path(CGLTF_INCLUDE_DIR cgltf.h REQUIRED)
target_include_directories(ArcAssets PRIVATE "${CGLTF_INCLUDE_DIR}")

set_target_properties(ArcAssets PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcAssets
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcAssets
    PUBLIC Arc::Core
    PRIVATE nlohmann_json::nlohmann_json
)

target_compile_features(ArcAssets PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ArcAssets PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcAssets PRIVATE -Wall -Wextra -Wpedantic)
endif()
