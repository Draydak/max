include(versions)
include(FetchContent)

if(EXISTS ${PROJECT_SOURCE_DIR}/dependencies/${ICU_FILE})
	file(${ICU_HASH_TYPE} ${PROJECT_SOURCE_DIR}/dependencies/${ICU_FILE} ICU_FILE_HASH)

	if(${ICU_FILE_HASH} STREQUAL ${ICU_HASH})
		set(ICU_URI file://${PROJECT_SOURCE_DIR}/dependencies/${ICU_FILE})
	endif()
endif()

set(ICU_PATCH ${Patch_EXECUTABLE} -p0 < ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patches/icu.patch)

FetchContent_Declare(
	ICU
	TIMEOUT 60
	URL ${ICU_URI}
	URL_HASH ${ICU_HASH_TYPE}=${ICU_HASH}
	DOWNLOAD_EXTRACT_TIMESTAMP FALSE
	OVERRIDE_FIND_PACKAGE
	PATCH_COMMAND ${ICU_PATCH}
	UPDATE_DISCONNECTED TRUE
)

# Force Release build without debug info (treat as system library)
set(CMAKE_BUILD_TYPE_BACKUP ${CMAKE_BUILD_TYPE})
set(CMAKE_BUILD_TYPE Release)

FetchContent_MakeAvailable(ICU)

# Restore build configuration
set(CMAKE_BUILD_TYPE ${CMAKE_BUILD_TYPE_BACKUP})

# The sources come with ICU's full common data package; rpk keeps the items that the game uses (cmake/rpk.cmake).
string(REGEX MATCH "^[0-9]+" ICU_VERSION_MAJOR "${ICU_VERSION}")
set(ICU_DATA_PACKAGE "${icu_SOURCE_DIR}/source/data/in/icudt${ICU_VERSION_MAJOR}l.dat")
