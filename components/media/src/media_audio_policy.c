#include "media_audio_policy.h"

media_audio_decision_t media_audio_decide_command(media_command_kind_t command, bool sd_ready,
                                                  bool codec_ready, int tracks, int index,
                                                  media_player_state_t state, bool visible)
{
    media_audio_decision_t result = {0};
    if (!sd_ready) {
        result.effect = MEDIA_AUDIO_NO_CARD;
    } else if (!codec_ready) {
        result.effect = MEDIA_AUDIO_NO_CODEC;
    } else if (tracks <= 0) {
        result.effect = MEDIA_AUDIO_NO_TRACK;
    } else if (command == MEDIA_COMMAND_AUDIO_NEXT || command == MEDIA_COMMAND_AUDIO_PREV) {
        result.effect = MEDIA_AUDIO_SELECT;
        const int delta = command == MEDIA_COMMAND_AUDIO_NEXT ? 1 : tracks - 1;
        result.track = (index + delta) % tracks;
    } else if (command == MEDIA_COMMAND_AUDIO_PLAY) {
        if (!visible) result.page = MEDIA_AUDIO_PAGE_REQUEST;
        if (state != MEDIA_PLAYER_PLAYING) result.effect = MEDIA_AUDIO_START;
    } else if (command == MEDIA_COMMAND_AUDIO_PAUSE || command == MEDIA_COMMAND_AUDIO_TOGGLE) {
        result.page = MEDIA_AUDIO_PAGE_DISMISS;
        if (state == MEDIA_PLAYER_PLAYING) result.effect = MEDIA_AUDIO_STOP_FEEDING;
        else if (command == MEDIA_COMMAND_AUDIO_TOGGLE) result.effect = MEDIA_AUDIO_START;
    }
    return result;
}

media_audio_slice_t media_audio_decide_slice(media_player_state_t state, bool visible, bool page_requested)
{
    if (state != MEDIA_PLAYER_PLAYING) return MEDIA_AUDIO_SKIP_SLICE;
    if (visible) return MEDIA_AUDIO_DECODE_SLICE;
    return page_requested ? MEDIA_AUDIO_SKIP_SLICE : MEDIA_AUDIO_PAUSE_SLICE;
}

media_player_state_t media_audio_selected_state(media_player_state_t previous, bool track_open)
{
    return previous == MEDIA_PLAYER_PLAYING && track_open ? MEDIA_PLAYER_PLAYING : MEDIA_PLAYER_STOPPED;
}
