# SPDX-License-Identifier: Apache-2.0
# The PSA Crypto provider of CONFIG_CRUX_ACCESS (Experimental). Access, the credential store and their PSA ports
# call PSA Crypto only, and docs/psa-crypto-qualification.md qualifies them on TF-PSA-Crypto and on wolfPSA.
# Threads call them at once, so the provider must lock what it shares:
#   mbed  TF-PSA-Crypto. The core's locks come from CONFIG_CRUX_PSA_THREADING or the product's own user
#         configuration, which the caller checks (CONFIG_TF_PSA_CRYPTO_USER_CONFIG).
#   wolf  wolfPSA on the wolfSSL module. CONFIG_WOLFPSA_THREAD_SAFE serialises its key store with one mutex, and
#         that mutex locks only in a multi-threaded wolfCrypt (wolfPSA src/psa_lock.h). The configuration shows
#         that only on the module's own Kconfig settings, so a settings file or an external library is refused.
# It reads Kconfig values and nothing else, so the Host job runs it in CMake's script mode.

# Sets <result> in the caller to "mbed" or "wolf", or stops the configuration naming what is missing.
function(crux_access_psa_profile result)
    if(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
        set(${result} "mbed" PARENT_SCOPE)
        return()
    endif()
    if(NOT CONFIG_WOLFPSA)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS needs the Mbed profile of PSA Crypto "
                            "(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS) or wolfPSA (CONFIG_WOLFPSA): "
                            "its ports are the PSA ports, qualified on those two providers")
    endif()
    if(NOT CONFIG_WOLFPSA_THREAD_SAFE)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS on wolfPSA needs its lock: set CONFIG_WOLFPSA_THREAD_SAFE=y")
    endif()
    if(NOT CONFIG_WOLFSSL_BUILTIN OR CONFIG_WOLFSSL_HAS_SETTINGS_FILE)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS on wolfPSA needs the wolfSSL module's own sources and Kconfig "
                            "settings (CONFIG_WOLFSSL_BUILTIN=y, and no CONFIG_WOLFSSL_SETTINGS_FILE), so that "
                            "the configuration can show a multi-threaded wolfCrypt")
    endif()
    if(CONFIG_WOLFSSL_SINGLE_THREADED)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt, under which "
                            "wolfPSA's lock locks: leave CONFIG_WOLFSSL_SINGLE_THREADED off")
    endif()
    set(${result} "wolf" PARENT_SCOPE)
endfunction()
