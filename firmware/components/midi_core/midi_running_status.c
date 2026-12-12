#include "midi_running_status.h"

int midi_running_status_filter(midi_running_status_t *rs, const uint8_t *in, int len, uint8_t *out)
{
    if (len <= 0) {
        return 0;
    }
    uint8_t first = in[0];
    int skip = 0;

    if (first >= 0xF8) {
        /* real time: no effect on running status */
    } else if (first >= 0xF0) {
        rs->status = 0;          /* SysEx start/end or system common */
    } else if (first >= 0x80) {
        if (first == rs->status) {
            skip = 1;
        } else {
            rs->status = first;
        }
    }
    /* first < 0x80: SysEx data continuing; running status is already off */

    for (int i = skip; i < len; i++) {
        out[i - skip] = in[i];
    }
    return len - skip;
}
