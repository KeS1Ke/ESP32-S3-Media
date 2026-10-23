#pragma once
#include "ai_control.h"
#include <stddef.h>
typedef enum { AI_NONE, AI_PLAY, AI_PAUSE, AI_NEXT, AI_PREVIOUS, AI_VOLUME } ai_action_t;
typedef struct { ai_action_t action; int value; char reply[AI_REPLY_MAX+1]; } ai_decision_t;
bool ai_url_valid(const char *url, bool optional);
bool ai_config_valid(const ai_config_t *config);
/* Strict single-action JSON. Never executes code returned by a model. */
bool ai_decision_parse(const char *json, ai_decision_t *out);
char *ai_chat_request(const ai_config_t *config, const char *text, const char *previous,
                      const char *previous_reply, int volume, int state, int tracks);
bool ai_chat_response(const char *json, ai_decision_t *out);
bool ai_asr_response(const char *json, char out[AI_TEXT_MAX+1]);
void ai_wav_header(unsigned char *out, unsigned samples);
