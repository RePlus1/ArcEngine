add_library(ArcExport STATIC WindowsExport.cpp PeImports.cpp)
add_library(Arc::Export ALIAS ArcExport)
set_target_properties(ArcExport PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_include_directories(ArcExport PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(ArcExport PUBLIC Arc::Project PRIVATE Arc::AI Arc::Assets Arc::Scripting Arc::Physics nlohmann_json::nlohmann_json)
target_compile_features(ArcExport PUBLIC cxx_std_20)

# Reuse the installed compiler's redistributable files; never install/download a runtime.
file(TO_CMAKE_PATH "${CMAKE_CXX_COMPILER}" ARC_COMPILER_PATH)
if(ARC_COMPILER_PATH MATCHES "^(.*)/VC/Tools/MSVC/[^/]+/bin/.*$")
    file(GLOB ARC_REDIST_CANDIDATES LIST_DIRECTORIES true
        "${CMAKE_MATCH_1}/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT")
    list(SORT ARC_REDIST_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
    foreach(ARC_REDIST_CANDIDATE IN LISTS ARC_REDIST_CANDIDATES)
        if(EXISTS "${ARC_REDIST_CANDIDATE}/msvcp140.dll")
            set(ARC_REDIST_DEFAULT "${ARC_REDIST_CANDIDATE}")
            break()
        endif()
    endforeach()
endif()
set(ARC_WINDOWS_REDIST_DIRECTORY "${ARC_REDIST_DEFAULT}" CACHE PATH "Existing x64 MSVC app-local redistributable directory")
target_compile_definitions(ArcExport PRIVATE
    ARC_WINDOWS_REDIST_DIRECTORY="${ARC_WINDOWS_REDIST_DIRECTORY}"
    ARC_WINDOWS_NOTICES_DIRECTORY="${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")
if(MSVC)
    target_compile_options(ArcExport PRIVATE /W4 /permissive-)
endif()

add_executable(ArcExportTool main.cpp)
set_target_properties(ArcExportTool PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_link_libraries(ArcExportTool PRIVATE Arc::Export Arc::Core)
