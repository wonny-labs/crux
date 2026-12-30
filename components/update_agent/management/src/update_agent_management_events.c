/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The event port of the update commands, as a thin translation onto the public emit. It holds no
 * state and takes no lock of its own. A record names the actor that the command copied from its
 * session, and a word for the reason or the image's area; never a file name, an image byte, a key
 * or a version.
 */
#include "update_agent_management_port.h"

#include <crux/security_event.h>

#include <string.h>

/* The subject word of a refusal or a failure, or NULL. */
static const char *reason_word(crux_update_result_t reason)
{
    switch (reason) {
    case CRUX_UPDATE_ERR_INVALID_ARGUMENT:
        return "invalid_argument";
    case CRUX_UPDATE_ERR_NOT_READY:
        return "not_ready";
    case CRUX_UPDATE_ERR_BUSY:
        return "busy";
    case CRUX_UPDATE_ERR_NOT_CONFIRMED:
        return "not_confirmed";
    case CRUX_UPDATE_ERR_STATE:
        return "state";
    case CRUX_UPDATE_ERR_SOURCE:
        return "source";
    case CRUX_UPDATE_ERR_FORMAT:
        return "format";
    case CRUX_UPDATE_ERR_LOAD_ADDRESS:
        return "load_address";
    case CRUX_UPDATE_ERR_LENGTH:
        return "length";
    case CRUX_UPDATE_ERR_TOO_LARGE:
        return "too_large";
    case CRUX_UPDATE_ERR_NOT_NEWER:
        return "not_newer";
    case CRUX_UPDATE_ERR_HASH:
        return "hash";
    case CRUX_UPDATE_ERR_SIGNATURE:
        return "signature";
    case CRUX_UPDATE_ERR_RECORD:
        return "record";
    case CRUX_UPDATE_ERR_ERASE:
        return "erase";
    case CRUX_UPDATE_ERR_WRITE:
        return "write";
    case CRUX_UPDATE_ERR_VERIFY:
        return "verify";
    case CRUX_UPDATE_ERR_REQUEST:
        return "request";
    case CRUX_UPDATE_ERR_CANCELLED:
        return "cancelled";
    case CRUX_UPDATE_ERR_IO:
        return "confirm"; /* The only call that returns it is the confirm. */
    case CRUX_UPDATE_ERR_COUNTER:
        return "counter";
    case CRUX_UPDATE_ERR_COUNTER_IO:
        return "counter_io";
    default:
        return NULL; /* A reason that the contract gives no word has no subject. */
    }
}

/* The result of a refusal: the image, the agent's state, or something that could not be read. */
static crux_security_event_result_t refusal_result(crux_update_result_t reason)
{
    switch (reason) {
    case CRUX_UPDATE_ERR_BUSY:
    case CRUX_UPDATE_ERR_NOT_CONFIRMED:
    case CRUX_UPDATE_ERR_STATE:
        return CRUX_SECURITY_EVENT_BUSY;
    case CRUX_UPDATE_ERR_SOURCE:
    case CRUX_UPDATE_ERR_COUNTER_IO:
    case CRUX_UPDATE_ERR_NOT_READY:
        return CRUX_SECURITY_EVENT_FAILED;
    default:
        return CRUX_SECURITY_EVENT_INVALID;
    }
}

void crux_update_management_port_event(crux_update_management_event_t event,
                                       const crux_update_management_actor_t *actor,
                                       crux_update_result_t reason, const char *area)
{
    crux_security_event_t record = {0};

    /* No default case: the compiler refuses a port event that this table does not map. */
    switch (event) {
    case CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_REQUESTED;
        record.result = CRUX_SECURITY_EVENT_OK;
        record.subject = area;
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_REFUSED;
        record.result = refusal_result(reason);
        record.subject = reason_word(reason);
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_FAILED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_FAILED;
        record.result = CRUX_SECURITY_EVENT_FAILED;
        record.subject = reason_word(reason);
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_CANCELLED;
        record.result = CRUX_SECURITY_EVENT_OK;
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_CONFIRMED;
        record.result = CRUX_SECURITY_EVENT_OK;
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_ACKNOWLEDGED;
        record.result = CRUX_SECURITY_EVENT_OK;
        break;
    case CRUX_UPDATE_MANAGEMENT_EVENT_RECOVERY_REQUESTED:
        record.id = CRUX_SECURITY_EVENT_ID_UPDATE_RECOVERY_REQUEST;
        record.result =
            reason == CRUX_UPDATE_OK ? CRUX_SECURITY_EVENT_OK : CRUX_SECURITY_EVENT_FAILED;
        break;
    }
    /* The actor was copied when the command started; none names nobody. */
    if (actor != NULL) {
        size_t length = actor->address_length <= sizeof(record.source) ? actor->address_length
                                                                       : sizeof(record.source);
        record.channel = actor->channel;
        record.source_length = (uint8_t)length;
        memcpy(record.source, actor->address, length);
        if (actor->user[0] != '\0') {
            record.user = actor->user;
        }
    }
    crux_security_event_emit(&record);
}
