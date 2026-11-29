add_library(kwm_restoration STATIC
    desktop_mapper.cpp
    desktop_mapper.h
    restoration_plan.cpp
    restoration_plan.h
    restoration_planner.cpp
    restoration_planner.h
    runtime_snapshot.cpp
    runtime_snapshot.h
    window_match.h
    window_matcher.cpp
    window_matcher.h
)

add_library(KDEWorkspaceManager::Restoration ALIAS kwm_restoration)

target_include_directories(kwm_restoration
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
)

target_link_libraries(kwm_restoration
    PUBLIC
        KDEWorkspaceManager::Profiles
        Qt6::Core
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(kwm_restoration PRIVATE -Wall -Wextra -Wpedantic)
endif()
