# SPDX-License-Identifier: Apache-2.0
# The crypto profile of an SSH image (ADR-0034). wolfSSH always computes with wolfCrypt. The profiles differ in what
# provides PSA Crypto and TLS to the rest of the image:
#   wolf  The Wolf profile, or an image with neither. It has no rule here.
#   mbed  Mbed TLS provides both, and wolfSSL is built without its TLS layer (Experimental). SSH takes its random
#         numbers from PSA, so this profile has rules for the random source too.
# Every other image with Mbed TLS is refused, because it would have two TLS stacks, a wolfCrypt AES core whose timing
# depends on the key, a PSA core without locks, or a random source that is not secure. The message lists every fault.
#
# It reads variables and nothing else, so the Host job runs it in CMake's script mode
# (tests/build/test_ssh_crypto_profile.py).
#
# CRUX_SSH_TEST_IMAGE, set before find_package(Zephyr) and refused outside native_sim, declares a test image, which
# may use test random sources. CONFIG_FAKE_ENTROPY_NATIVE_SIM has no rule here: it exists on native_sim only and does
# not fall back.

# Sets <result> in the caller to "wolf" or "mbed", or stops the configuration naming every fault.
function(crux_ssh_crypto_profile result)
    if(NOT CONFIG_MBEDTLS AND NOT CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
        set(${result} "wolf" PARENT_SCOPE)
        return()
    endif()

    set(faults "")
    if(NOT CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
        list(APPEND faults "Mbed TLS is not the PSA provider: set CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y")
    endif()
    if(CONFIG_WOLFPSA)
        list(APPEND faults "a second PSA provider: leave CONFIG_WOLFPSA off")
    endif()
    if(NOT CONFIG_WOLFSSL_CRYPTO_ONLY)
        list(APPEND faults "a second TLS stack: set CONFIG_WOLFSSL_CRYPTO_ONLY=y")
    endif()
    if(NOT CONFIG_WOLFSSL_AES_CONSTANT_TIME)
        list(APPEND faults "AES for SSH whose timing depends on the key: set CONFIG_WOLFSSL_AES_CONSTANT_TIME=y")
    endif()
    if(NOT CONFIG_WOLFSSL_BUILTIN)
        list(APPEND faults "a wolfSSL library that Kconfig does not describe: set CONFIG_WOLFSSL_BUILTIN=y")
    endif()
    if(CONFIG_WOLFSSL_HAS_SETTINGS_FILE OR NOT "${CONFIG_WOLFSSL_SETTINGS_FILE}" STREQUAL "")
        list(APPEND faults "wolfSSL settings that Kconfig does not describe: leave CONFIG_WOLFSSL_SETTINGS_FILE empty")
    endif()
    if(CONFIG_WOLFSSL_SINGLE_THREADED)
        list(APPEND faults "a wolfCrypt without locks: leave CONFIG_WOLFSSL_SINGLE_THREADED off")
    endif()
    # Threads of SSH, HTTPS and Access call the core at once, so its locks do not depend on CONFIG_CRUX_ACCESS.
    if(NOT CONFIG_TF_PSA_CRYPTO_USER_CONFIG)
        list(APPEND faults "a PSA core without locks: set CONFIG_CRUX_PSA_THREADING=y, or name locks of your own in CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE")
    endif()
    if(CONFIG_CRUX_SYSLOG)
        list(APPEND faults "remote syslog without a transport: leave CONFIG_CRUX_SYSLOG off, because CONFIG_WOLFSSL_CRYPTO_ONLY removes the TLS layer of its only transport")
    endif()

    set(test_image OFF)
    if(CRUX_SSH_TEST_IMAGE)
        if(CONFIG_BOARD_NATIVE_SIM)
            set(test_image ON)
        else()
            list(APPEND faults "CRUX_SSH_TEST_IMAGE declares a native_sim test image, and this is another board")
        endif()
    endif()
    # The entropy driver route is Zephyr's default over a device that gives a seed. zephyr/CMakeLists.txt and
    # wolf_ssh_settings.cmake give it the source that fails when the device fails (cmake/CruxMbedtlsEntropy.cmake).
    if(NOT CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY AND NOT CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG)
        list(APPEND faults "no secure random source for PSA: give the board an entropy driver, or set CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y")
    endif()
    if(NOT test_image)
        if(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG AND CONFIG_ENTROPY_NEEDS_PRNG)
            list(APPEND faults "random numbers taken directly from a device that gives only a seed (CONFIG_ENTROPY_NEEDS_PRNG): set CONFIG_MBEDTLS_PSA_CRYPTO_LEGACY_RNG=y")
        endif()
        foreach(name IN ITEMS CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG CONFIG_TEST_RANDOM_GENERATOR
                CONFIG_TEST_CSPRNG_GENERATOR CRUX_MBEDTLS_ENTROPY_CONTROL)
            if(${name})
                list(APPEND faults "a random source for tests only: leave ${name} off")
            endif()
        endforeach()
    endif()

    if(faults)
        set(text "")
        set(number 0)
        foreach(fault IN LISTS faults)
            math(EXPR number "${number} + 1")
            string(APPEND text " (${number}) ${fault}.")
        endforeach()
        message(FATAL_ERROR "SSH needs the Wolf profile, or Mbed TLS as the only TLS stack with wolfCrypt for SSH. "
                            "This image has these faults:${text} "
                            "See docs/plans/secure-management-design.md#provider-profiles")
    endif()
    set(${result} "mbed" PARENT_SCOPE)
endfunction()
