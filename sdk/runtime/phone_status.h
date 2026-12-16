// Optional names for logs. Different phone.h calls reuse the same numbers.
#pragma once
#include "phone.h"
#include "proto.h"

#define FB_STATUS_CASE(name) case name: return #name
static inline const char *phone_job_status_name(int status) {
    switch (status) {
    FB_STATUS_CASE(PHONE_JOB_DONE); FB_STATUS_CASE(PHONE_JOB_CANCELLED); FB_STATUS_CASE(PHONE_JOB_BUSY);
    FB_STATUS_CASE(PHONE_JOB_STOPPED); FB_STATUS_CASE(PHONE_JOB_BAD); FB_STATUS_CASE(PHONE_JOB_FAILED);
    default: return "UNKNOWN";
    }
}
static inline const char *phone_text_status_name(int status) {
    switch (status) {
    FB_STATUS_CASE(PHONE_TEXT_OK); FB_STATUS_CASE(PHONE_TEXT_CANCELLED); FB_STATUS_CASE(PHONE_TEXT_PENDING);
    FB_STATUS_CASE(PHONE_TEXT_BUSY); FB_STATUS_CASE(PHONE_TEXT_NOGAME); FB_STATUS_CASE(PHONE_TEXT_FAILED);
    default: return "UNKNOWN";
    }
}
static inline const char *phone_toast_status_name(int status) {
    switch (status) {
    case 0: return "OK";
    FB_STATUS_CASE(PHONE_TOAST_LIMITED); FB_STATUS_CASE(PHONE_TOAST_BUSY); FB_STATUS_CASE(PHONE_TOAST_OFF);
    FB_STATUS_CASE(PHONE_TOAST_NOGAME); FB_STATUS_CASE(PHONE_TOAST_BAD); FB_STATUS_CASE(PHONE_TOAST_NOHOST);
    default: return "UNKNOWN";
    }
}
static inline const char *phone_game_status_name(int status) {
    switch (status) {
    FB_STATUS_CASE(PHONE_GAME_OK); FB_STATUS_CASE(PHONE_GAME_GONE); FB_STATUS_CASE(PHONE_GAME_FAULT);
    FB_STATUS_CASE(PHONE_GAME_WRONG); FB_STATUS_CASE(PHONE_GAME_BAD);
    default: return "UNKNOWN";
    }
}
static inline const char *phone_native_status_name(int status) {
    switch (status) {
    FB_STATUS_CASE(PHONE_NATIVE_OK); FB_STATUS_CASE(PHONE_NATIVE_BUSY); FB_STATUS_CASE(PHONE_NATIVE_TIMEOUT);
    FB_STATUS_CASE(PHONE_NATIVE_NOGAME); FB_STATUS_CASE(PHONE_NATIVE_BAD); FB_STATUS_CASE(PHONE_NATIVE_OLDHOST);
    FB_STATUS_CASE(PHONE_NATIVE_WRONG_GAME);
    default: return "UNKNOWN";
    }
}
static inline const char *phone_code_status_name(int status) {
    switch (status) {
    FB_STATUS_CASE(PH_CODE_OK); FB_STATUS_CASE(PH_CODE_NOGAME); FB_STATUS_CASE(PH_CODE_NOPOOL);
    FB_STATUS_CASE(PH_CODE_FULL); FB_STATUS_CASE(PH_CODE_FAR); FB_STATUS_CASE(PH_CODE_BAD);
    FB_STATUS_CASE(PH_CODE_NOBLOCK); FB_STATUS_CASE(PH_CODE_BUSY); FB_STATUS_CASE(PH_CODE_WRITE);
    FB_STATUS_CASE(PH_CODE_RANGE); FB_STATUS_CASE(PH_CODE_NOHOST); FB_STATUS_CASE(PH_CODE_OLDHOST);
    default: return "UNKNOWN";
    }
}
#undef FB_STATUS_CASE
