# Local CMake find-module for nlohmann_json using the project-local Python venv.
# This keeps the repo buildable in environments where the system package is absent
# but the header bundle is installed in the active Python environment.

find_path(nlohmann_json_INCLUDE_DIR
    NAMES nlohmann/json.hpp
    PATHS
        "$ENV{VIRTUAL_ENV}/lib/python3.11/site-packages/nlohmann_json/include"
        "$ENV{HOME}/fyp/.venv/lib/python3.11/site-packages/nlohmann_json/include"
        "/usr/include"
        "/usr/local/include"
        PATH_SUFFIXES include
)

if(nlohmann_json_INCLUDE_DIR)
    set(nlohmann_json_FOUND TRUE)
    set(nlohmann_json_INCLUDE_DIRS "${nlohmann_json_INCLUDE_DIR}")
endif()

if(nlohmann_json_FOUND AND NOT TARGET nlohmann_json::nlohmann_json)
    add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
    set_target_properties(nlohmann_json::nlohmann_json PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${nlohmann_json_INCLUDE_DIRS}"
    )
endif()

mark_as_advanced(nlohmann_json_INCLUDE_DIR)
