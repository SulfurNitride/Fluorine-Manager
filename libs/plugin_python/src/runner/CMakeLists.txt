cmake_minimum_required(VERSION 3.16)

if(NOT TARGET mo2::uibase)
  find_package(mo2-uibase CONFIG REQUIRED)
endif()

# Embed the case-insensitive file access module (see fluorine_casefold.py) so it
# needs no packaging; re-run configure when it changes.
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/fluorine_casefold.py CASEFOLD_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	${CMAKE_CURRENT_SOURCE_DIR}/fluorine_casefold.py)
configure_file(casefold_source.h.in
	${CMAKE_CURRENT_BINARY_DIR}/generated/casefold_source.h @ONLY)

# The same for running Windows programs that plugins start (see fluorine_winexe.py).
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/fluorine_winexe.py WINEXE_SOURCE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	${CMAKE_CURRENT_SOURCE_DIR}/fluorine_winexe.py)
configure_file(winexe_source.h.in
	${CMAKE_CURRENT_BINARY_DIR}/generated/winexe_source.h @ONLY)

add_library(runner SHARED
	error.h
	pythonrunner.cpp
	pythonrunner.h
	pythonutils.h
	pythonutils.cpp
)
mo2_configure_target(runner
	NO_SOURCES
	WARNINGS 4
	EXTERNAL_WARNINGS 4
	AUTOMOC ON
	TRANSLATIONS OFF
)
mo2_default_source_group()
target_link_libraries(runner PUBLIC mo2::uibase PRIVATE pybind11::embed pybind11::qt)
target_include_directories(runner PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
	PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_definitions(runner PRIVATE RUNNER_BUILD)
if(NOT MSVC)
  target_compile_options(runner PRIVATE -Wno-attributes)
endif()
if(NOT WIN32 AND Python_SHARED_LIBRARY)
  get_filename_component(_pylib_name "${Python_SHARED_LIBRARY}" NAME)
  target_compile_definitions(runner PRIVATE
    MO2_PYTHON_SHARED_LIBRARY="${_pylib_name}")
endif()

# proxy will install runner

# force runner to build mobase
add_dependencies(runner mobase)
