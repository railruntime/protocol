# SPDX-License-Identifier: GPL-3.0-only
# Compile the shared production sources only. Host test drivers define main().
set(cpp "${CMAKE_CURRENT_LIST_DIR}/../../cpp")
idf_component_register(SRCS "${cpp}/wire.cpp" "${cpp}/control.cpp"
                       INCLUDE_DIRS "${cpp}")
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
