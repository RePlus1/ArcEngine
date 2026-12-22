add_library(ArcAI STATIC
    AIConfiguration.cpp
    AIRequestPolicies.cpp
    ChatCompletionDecoder.cpp
    RequestManager.cpp
    WinHttpProvider.cpp
)
add_library(Arc::AI ALIAS ArcAI)
set_target_properties(ArcAI PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_include_directories(ArcAI PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(ArcAI PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(ArcAI PRIVATE winhttp)
endif()
target_compile_features(ArcAI PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(ArcAI PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcAI PRIVATE -Wall -Wextra -Wpedantic)
endif()
