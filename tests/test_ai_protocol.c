#include "ai_protocol.h"
#include "cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void)
{
    ai_config_t c={.endpoint=AI_DEFAULT_URL,.model=AI_DEFAULT_MODEL};
    assert(ai_config_valid(&c));
    const char *bad[]={"http://example.com/v1","https://user:pass@example.com/v1","https://example.com/a?key=secret","https://example.com/a#x","https:///v1","https://example.com/a\r\nx","https://example.com/a\\x"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i)assert(!ai_url_valid(bad[i],false));
    ai_decision_t d;
    assert(ai_decision_parse("{\"action\":\"play\",\"reply\":\"好的\"}",&d)&&d.action==AI_PLAY);
    assert(ai_decision_parse("{\"action\":\"volume\",\"value\":30,\"reply\":\"好的\"}",&d)&&d.value==30);
    const char *invalid[]={
        "{\"action\":\"volume\",\"value\":101,\"reply\":\"x\"}",
        "{\"action\":\"volume\",\"value\":-1,\"reply\":\"x\"}",
        "{\"action\":\"volume\",\"value\":1.5,\"reply\":\"x\"}",
        "{\"action\":\"volume\",\"value\":\"30\",\"reply\":\"x\"}",
        "{\"action\":\"volume\",\"reply\":\"x\"}",
        "{\"action\":\"play\",\"value\":1,\"reply\":\"x\"}",
        "{\"action\":\"delete\",\"reply\":\"x\"}",
        "{\"action\":\"play\",\"action\":\"pause\",\"reply\":\"x\"}",
        "{\"action\":\"play\",\"reply\":\"x\",\"shell\":\"rm -rf /\"}",
        "{\"action\":\"play\\u0000\",\"reply\":\"x\"}",
        "[{\"action\":\"play\",\"reply\":\"x\"}]",
        "{\"action\":\"play\",\"reply\":\"x\"} trailing",
        "```json\n{\"action\":\"play\",\"reply\":\"x\"}\n```"};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);++i)assert(!ai_decision_parse(invalid[i],&d));
    const char *response="{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"content\":\"{\\\"action\\\":\\\"next\\\",\\\"reply\\\":\\\"好的\\\"}\"}}]}";
    assert(ai_chat_response(response,&d)&&d.action==AI_NEXT);
    assert(!ai_chat_response("{\"choices\":[{\"finish_reason\":\"length\",\"message\":{\"content\":\"{}\"}}]}",&d));
    char text[AI_TEXT_MAX+1];
    assert(ai_asr_response("{\"text\":\"播放音乐\"}",text)&&!strcmp(text,"播放音乐"));
    assert(!ai_asr_response("{\"text\":\"\"}",text));
    assert(!ai_asr_response("{\"text\":\"a\\u0000b\"}",text));
    char *body=ai_chat_request(&c,"play \"quoted\"\ntext","previous","ok",35,0,3);
    cJSON *json=cJSON_Parse(body);assert(json);cJSON *m=cJSON_GetObjectItemCaseSensitive(json,"messages");
    assert(cJSON_GetArraySize(m)==4);
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(m,3),"content")->valuestring,"play \"quoted\"\ntext"));
    assert(!strstr(body,"api_key"));cJSON_Delete(json);free(body);
    unsigned char wav[44];ai_wav_header(wav,16000);
    assert(!memcmp(wav,"RIFF",4)&&!memcmp(wav+8,"WAVEfmt ",8));assert(wav[22]==1&&wav[34]==16);
    assert((wav[40]|(wav[41]<<8))==32000);
    puts("PASS AI protocol: strict allowlist, duplicate/extra fields, JSON injection, completion truncation, ASR and WAV");
}
