# Gives the application ca.der.inc, the bytes of the CA certificate that the broker certificate must chain to.
# The build makes it from CONFIG_CRUX_SAMPLE_MQTT_CA_FILE, or, if that is empty, from a new test CA whose
# broker certificate and key stay in the build folder. The repository holds no certificate or key.
find_program(CRUX_SAMPLE_OPENSSL openssl REQUIRED)
set(credentials "${CMAKE_BINARY_DIR}/mqtt_credentials")
set(tool "${CMAKE_CURRENT_LIST_DIR}/credentials.py")
file(MAKE_DIRECTORY "${credentials}")
if(CONFIG_CRUX_SAMPLE_MQTT_CA_FILE STREQUAL "")
    message(NOTICE "MQTT publisher: no CA file is set, so this image trusts a test CA in ${credentials}")
    add_custom_command(OUTPUT "${credentials}/ca.crt"
        COMMAND ${PYTHON_EXECUTABLE} "${tool}" --openssl "${CRUX_SAMPLE_OPENSSL}"
                --name "${CONFIG_CRUX_SAMPLE_MQTT_BROKER_NAME}" "${credentials}"
        DEPENDS "${tool}" VERBATIM)
    set(ca "${credentials}/ca.crt")
else()
    set(ca "${CONFIG_CRUX_SAMPLE_MQTT_CA_FILE}")
endif()
add_custom_command(OUTPUT "${credentials}/ca.der"
    COMMAND "${CRUX_SAMPLE_OPENSSL}" x509 -in "${ca}" -outform DER -out "${credentials}/ca.der"
    DEPENDS "${ca}" VERBATIM)
generate_inc_file_for_target(app "${credentials}/ca.der" "${ZEPHYR_BINARY_DIR}/include/generated/ca.der.inc")
