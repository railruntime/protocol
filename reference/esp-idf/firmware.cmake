# SPDX-License-Identifier: GPL-3.0-only
# Refresh both source revisions on incremental builds too. The generator only
# rewrites its header when a revision changes.
idf_build_get_property(rr_python PYTHON)
set(rr_header "${CMAKE_CURRENT_BINARY_DIR}/rr_revision.hpp")
add_custom_target(rr_revision
    COMMAND "${rr_python}" "${CMAKE_CURRENT_LIST_DIR}/revision.py"
            "${PROJECT_DIR}" "${rr_header}"
    BYPRODUCTS "${rr_header}"
    VERBATIM)
add_dependencies(${COMPONENT_LIB} rr_revision)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_CURRENT_LIST_DIR}")
