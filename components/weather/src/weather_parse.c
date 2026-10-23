#include "weather_parse.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>

bool weather_valid_key(const char *s)
{
    if (!s || strlen(s)!=32) return false;
    for (;*s;++s) if (!((*s>='0'&&*s<='9')||(*s>='a'&&*s<='f')||(*s>='A'&&*s<='F'))) return false;
    return true;
}
bool weather_valid_city(const char *s)
{
    if (!s || strlen(s)!=6) return false;
    for (;*s;++s) if (*s<'0'||*s>'9') return false;
    return true;
}
static bool field(const cJSON *obj, const char *name, char *dst, size_t cap)
{
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(obj,name);
    if (!cJSON_IsString(v) || !v->valuestring[0] || strlen(v->valuestring)>=cap) return false;
    for (const unsigned char *s=(const unsigned char *)v->valuestring;*s;++s)
        if (*s<32 || *s==127) return false;
    strcpy(dst,v->valuestring);
    return true;
}
bool weather_parse(const char *json, size_t length, const char *city, bool forecast,
                   weather_data_t *out, int *api_code)
{
    if (api_code) *api_code=0;
    if (!json || !out || !weather_valid_city(city) || length>16384 ||
        strlen(json)!=length || strstr(json,"\\u0000")) return false;
    cJSON *root=cJSON_ParseWithOpts(json,NULL,true);
    char status[2],code[6];
    bool ok=field(root,"status",status,sizeof(status)) && field(root,"infocode",code,sizeof(code));
    if (ok) {
        for (const char *p=code;*p;++p) if (*p<'0'||*p>'9') ok=false;
        if (ok && api_code) *api_code=atoi(code);
    }
    ok=ok && !strcmp(status,"1") && !strcmp(code,"10000");
    const cJSON *list=cJSON_GetObjectItemCaseSensitive(root,forecast?"forecasts":"lives");
    const cJSON *item=cJSON_GetArrayItem(list,0);
    weather_data_t next=*out;
    char adcode[7];
    ok=ok && cJSON_IsArray(list) && cJSON_GetArraySize(list)==1 &&
       field(item,"adcode",adcode,sizeof(adcode)) && !strcmp(adcode,city);
#define GET(obj,key,dst) (field(obj,key,dst,sizeof(dst)))
    if (ok && forecast) {
        ok=GET(item,"reporttime",next.forecast_time);
        const cJSON *casts=cJSON_GetObjectItemCaseSensitive(item,"casts");
        int count=cJSON_GetArraySize(casts);
        ok=ok && cJSON_IsArray(casts) && count>0 && count<=WEATHER_DAYS;
        memset(next.days,0,sizeof(next.days)); next.day_count=ok?count:0;
        for (int i=0;ok && i<count;++i) {
            const cJSON *d=cJSON_GetArrayItem(casts,i); weather_day_t *v=&next.days[i];
            ok=GET(d,"date",v->date) && GET(d,"week",v->week) &&
               GET(d,"dayweather",v->dayweather) && GET(d,"nightweather",v->nightweather) &&
               GET(d,"daytemp",v->daytemp) && GET(d,"nighttemp",v->nighttemp) &&
               GET(d,"daywind",v->daywind) && GET(d,"nightwind",v->nightwind) &&
               GET(d,"daypower",v->daypower) && GET(d,"nightpower",v->nightpower);
        }
    } else if (ok) {
        ok=GET(item,"city",next.city) && GET(item,"province",next.province) &&
           GET(item,"adcode",next.adcode) && GET(item,"reporttime",next.reporttime) &&
           GET(item,"weather",next.weather) && GET(item,"temperature",next.temperature) &&
           GET(item,"humidity",next.humidity) && GET(item,"winddirection",next.winddirection) &&
           GET(item,"windpower",next.windpower);
    }
#undef GET
    cJSON_Delete(root);
    if (ok) *out=next;
    return ok;
}
