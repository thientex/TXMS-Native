cmake_minimum_required(VERSION 3.22)
project(TXMSNative VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(TXMS_BUILD_MODE "debug-online" CACHE STRING "debug-online, debug-local or production")
set_property(CACHE TXMS_BUILD_MODE PROPERTY STRINGS debug-online debug-local production)
option(TXMS_HOST_TESTS "Build the portable core and host tests instead of libTXMS.so" OFF)

# Manager pin. Defaults target the fixture Binder test service and its test-only key
# (Fixture/Keys/FixtureManager.p12); BuildReport.json records the values in every package.
set(TXMS_MANAGER_PACKAGE "TXMS.Fixture.Manager" CACHE STRING "Manager application package")
set(TXMS_MANAGER_SERVICE "TXMS.Fixture.Manager.ManagerService" CACHE STRING "Manager bound service class")
set(TXMS_MANAGER_CERT_SHA256 "1a38576687d190f925a78bc25ac773c63d76ad9d882292d08aac57ae10c8b868"
    CACHE STRING "Lowercase hex SHA-256 of the Manager signing certificate")
set(TXMS_BOOTSTRAP_DEADLINE_MS 30000 CACHE STRING "Bootstrap deadline in milliseconds (provisional)")

if(TXMS_BUILD_MODE STREQUAL "debug-online")
    set(TXMS_DEBUG_BUILD_VALUE 1)
    set(TXMS_DEBUG_LOCAL_VALUE 0)
elseif(TXMS_BUILD_MODE STREQUAL "debug-local")
    set(TXMS_DEBUG_BUILD_VALUE 1)
    set(TXMS_DEBUG_LOCAL_VALUE 1)
elseif(TXMS_BUILD_MODE STREQUAL "production")
    set(TXMS_DEBUG_BUILD_VALUE 0)
    set(TXMS_DEBUG_LOCAL_VALUE 0)
else()
    message(FATAL_ERROR "Unknown TXMS_BUILD_MODE '${TXMS_BUILD_MODE}'")
endif()

if(NOT TXMS_MANAGER_CERT_SHA256 MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "TXMS_MANAGER_CERT_SHA256 must be lowercase hex")
endif()
string(LENGTH "${TXMS_MANAGER_CERT_SHA256}" managerDigestLength)
if(NOT managerDigestLength EQUAL 64)
    message(FATAL_ERROR "TXMS_MANAGER_CERT_SHA256 must be 64 hex characters")
endif()
if(NOT TXMS_BOOTSTRAP_DEADLINE_MS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "TXMS_BOOTSTRAP_DEADLINE_MS must be a positive integer")
endif()

set(generatedDirectory "${CMAKE_CURRENT_BINARY_DIR}/Generated")
configure_file(Source/Platform/BuildConfig.hpp.in "${generatedDirectory}/BuildConfig.hpp" @ONLY)

set(portableSources
    Source/Bootstrap/BootstrapMachine.cpp
    Source/Bootstrap/BootstrapWatchdog.cpp
    Source/Numeric/NumericValue.cpp
    Source/RuleEngine/ConditionEvaluator.cpp
    Source/Identity/AppIdentity.cpp
    Source/IPC/ManagerTrust.cpp
    Source/IPC/Protocol.cpp
    Source/Platform/DebugLog.cpp
    Source/Platform/Process.cpp)

set(warningOptions -Wall -Wextra -Wpedantic -Wshadow -Werror)

add_library(TXMSPortable STATIC ${portableSources})
target_include_directories(TXMSPortable PUBLIC "${generatedDirectory}")
target_compile_options(TXMSPortable PRIVATE ${warningOptions})

if(TXMS_HOST_TESTS)
    enable_testing()
    add_executable(HostTests Tests/Host/HostTests.cpp)
    target_link_libraries(HostTests PRIVATE TXMSPortable pthread)
    target_compile_options(HostTests PRIVATE ${warningOptions})
    add_test(NAME HostTests COMMAND HostTests)

    add_executable(BootstrapWatchdogTests Tests/Host/BootstrapWatchdogTests.cpp)
    target_link_libraries(BootstrapWatchdogTests PRIVATE TXMSPortable pthread)
    target_compile_options(BootstrapWatchdogTests PRIVATE ${warningOptions})
    add_test(NAME BootstrapWatchdogTests COMMAND BootstrapWatchdogTests)

    add_executable(ConditionTests Tests/Host/ConditionTests.cpp)
    target_link_libraries(ConditionTests PRIVATE TXMSPortable pthread)
    target_compile_options(ConditionTests PRIVATE ${warningOptions})
    add_test(NAME ConditionTests COMMAND ConditionTests)
    return()
endif()

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "libTXMS.so targets Android arm64-v8a only")
endif()

add_library(TXMS SHARED
    Main.cpp
    Source/Bootstrap/Bootstrap.cpp
    Source/Bridge/JavaBindings.cpp
    Source/Bridge/JniSupport.cpp
    Source/Bridge/NativeEntry.cpp
    Source/Identity/IdentityReader.cpp
    Source/IPC/ManagerChannel.cpp)
target_link_libraries(TXMS PRIVATE TXMSPortable)
target_compile_options(TXMS PRIVATE ${warningOptions})

# Only JNI_OnLoad is exported; everything else is hidden so Production exposes no internals.
foreach(target TXMS TXMSPortable)
    set_target_properties(${target} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON)
    target_compile_options(${target} PRIVATE -ffunction-sections -fdata-sections)
endforeach()
target_link_options(TXMS PRIVATE
    -Wl,--gc-sections
    -Wl,--no-undefined
    -Wl,-z,max-page-size=16384
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/Source/Bridge/Exports.map")
set_target_properties(TXMS PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/Bridge/Exports.map")

if(TXMS_DEBUG_BUILD_VALUE)
    target_link_libraries(TXMS PRIVATE log)
endif()
