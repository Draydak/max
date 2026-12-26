include(versions)
include(FetchContent)

if(EXISTS ${PROJECT_SOURCE_DIR}/dependencies/${LZ4_FILE})
	file(${LZ4_HASH_TYPE} ${PROJECT_SOURCE_DIR}/dependencies/${LZ4_FILE} LZ4_FILE_HASH)

	if(${LZ4_FILE_HASH} STREQUAL ${LZ4_HASH})
		set(LZ4_URI file://${PROJECT_SOURCE_DIR}/dependencies/${LZ4_FILE})
	endif()
endif()

set(LZ4_BUILD_CLI OFF CACHE BOOL "Do not build lz4 CLI program")
set(LZ4_POSITION_INDEPENDENT_LIB ON CACHE BOOL "Use position independent code")

# Shared builds link LZ4 statically too: only its standalone mode builds a shared library, and that mode installs the
# library, its headers and its CMake package files into the game's packages.
set(LZ4_BUNDLED_MODE ON)

FetchContent_Declare(
	LZ4
	TIMEOUT 60
	URL ${LZ4_URI}
	URL_HASH ${LZ4_HASH_TYPE}=${LZ4_HASH}
	DOWNLOAD_EXTRACT_TIMESTAMP FALSE
	SOURCE_SUBDIR build/cmake
	OVERRIDE_FIND_PACKAGE
	UPDATE_DISCONNECTED TRUE
)

# Force Release build without debug info (treat as system library)
set(CMAKE_BUILD_TYPE_BACKUP ${CMAKE_BUILD_TYPE})
set(CMAKE_BUILD_TYPE Release)

FetchContent_MakeAvailable(LZ4)

# Restore build configuration
set(CMAKE_BUILD_TYPE ${CMAKE_BUILD_TYPE_BACKUP})

if(TARGET lz4_static AND NOT TARGET lz4::static)
	add_library(lz4::static ALIAS lz4_static)
endif()
