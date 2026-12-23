// The console's error pop-up ("a communication error has occurred", with a code). On the Switch nn::err::ShowError opens
// a system applet and waits until the player closes it. We have no applets, so the game waited for ever: it froze when
// the other player of a Link Trade quit. Replaced here: the code goes to the log and the pop-up counts as closed. The
// game then shows its own message or goes back to where it was.
#include "../hle.h"
#include "../ipc.h"

static void log_result(uint32_t result) {
    LOG("[err] the game reports error %04u-%04u\n", 2000 + (result & 0x1FF), result >> 9 & 0x1FFF);
}

// ErrorCode = {uint32_t category, number}: passed in one register
static void log_code(uint64_t code) { LOG("[err] the game reports error %04u-%04u\n", (uint32_t)code, (uint32_t)(code >> 32)); }

HLE_FUNC("_ZN2nn3err9ShowErrorENS_6ResultE", err_show_result) { log_result((uint32_t)c->x[0]); }
HLE_FUNC("_ZN2nn3err9ShowErrorENS0_9ErrorCodeE", err_show_code) { log_code(c->x[0]); }
HLE_FUNC("_ZN2nn3err20ShowErrorWithoutJumpENS_6ResultE", err_show_result_no_jump) { log_result((uint32_t)c->x[0]); }
HLE_FUNC("_ZN2nn3err20ShowErrorWithoutJumpENS0_9ErrorCodeE", err_show_code_no_jump) { log_code(c->x[0]); }
HLE_FUNC("_ZN2nn3err20ShowApplicationErrorERKNS0_19ApplicationErrorArgE", err_show_application) {
    (void)c;
    LOG("[err] the game reports an error of its own\n");
}

// ErrorResultVariant = {int32_t kind; union {uint32_t result; ErrorCode code;} at +4}: 1 holds a result, 2 a code
HLE_FUNC("_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE", err_show_variant) {
    const uint32_t *v = (const uint32_t *)(uintptr_t)c->x[0];
    if (v[0] == 2) log_code(v[1] | (uint64_t)v[2] << 32);
    else log_result(v[1]);
}
