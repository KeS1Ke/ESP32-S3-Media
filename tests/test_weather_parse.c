#include "weather_parse.h"
#include "cJSON.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static const char *live="{\"status\":\"1\",\"infocode\":\"10000\",\"lives\":[{\"province\":\"北京\",\"city\":\"东城区\",\"adcode\":\"110101\",\"weather\":\"晴\",\"temperature\":\"-2.5\",\"winddirection\":\"北\",\"windpower\":\"≤3\",\"humidity\":\"45\",\"reporttime\":\"2026-10-23 10:00:00\"}]}";
static const char *forecast="{\"status\":\"1\",\"infocode\":\"10000\",\"forecasts\":[{\"adcode\":\"110101\",\"reporttime\":\"2026-10-23 08:00:00\",\"casts\":[{\"date\":\"2026-10-23\",\"week\":\"5\",\"dayweather\":\"多云\",\"nightweather\":\"小雨\",\"daytemp\":\"12\",\"nighttemp\":\"-2\",\"daywind\":\"北\",\"nightwind\":\"南\",\"daypower\":\"≤3\",\"nightpower\":\"3-4\"}]}]}";
int main(void)
{
 assert(weather_valid_key("0123456789abcdef0123456789abcdef"));
 assert(!weather_valid_key("0123456789abcdef0123456789abcde&"));
 assert(!weather_valid_key("short")&&!weather_valid_key(NULL));
 assert(weather_valid_city("110101")&&!weather_valid_city("11010&")&&!weather_valid_city("1101010"));
 weather_data_t d={0};int code;
 assert(weather_parse(live,strlen(live),"110101",false,&d,&code));
 assert(code==10000&&!strcmp(d.city,"东城区")&&!strcmp(d.temperature,"-2.5"));
 assert(weather_parse(forecast,strlen(forecast),"110101",true,&d,&code));
 assert(d.day_count==1&&!strcmp(d.days[0].nightweather,"小雨")&&!strcmp(d.city,"东城区"));
 weather_data_t saved=d;
 assert(!weather_parse(live,strlen(live),"310101",false,&d,&code));
 assert(!memcmp(&saved,&d,sizeof(d)));
 const char *error="{\"status\":\"0\",\"infocode\":\"10003\",\"info\":\"DAILY_QUERY_OVER_LIMIT\"}";
 assert(!weather_parse(error,strlen(error),"110101",false,&d,&code)&&code==10003);
 char extra[2048];snprintf(extra,sizeof(extra),"%s garbage",live);
 assert(!weather_parse(extra,strlen(extra),"110101",false,&d,&code));
 assert(!weather_parse(live,strlen(live)-1,"110101",false,&d,&code));
 cJSON *j=cJSON_Parse(forecast),*casts=cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(j,"forecasts"),0),"casts");
 for(int i=0;i<3;++i)cJSON_AddItemToArray(casts,cJSON_Duplicate(cJSON_GetArrayItem(casts,0),true));
 char *text=cJSON_PrintUnformatted(j);assert(weather_parse(text,strlen(text),"110101",true,&d,&code)&&d.day_count==4);free(text);
 cJSON_AddItemToArray(casts,cJSON_Duplicate(cJSON_GetArrayItem(casts,0),true));text=cJSON_PrintUnformatted(j);
 assert(!weather_parse(text,strlen(text),"110101",true,&d,&code));free(text);cJSON_Delete(j);
 j=cJSON_Parse(live);cJSON *item=cJSON_GetArrayItem(cJSON_GetObjectItem(j,"lives"),0);
 char too_long[110];memset(too_long,'x',109);too_long[109]=0;cJSON_ReplaceItemInObject(item,"city",cJSON_CreateString(too_long));
 text=cJSON_PrintUnformatted(j);assert(!weather_parse(text,strlen(text),"110101",false,&d,&code));free(text);cJSON_Delete(j);
 puts("PASS weather parser: live/forecast, 1-4 days, UTF-8, signed temperatures, quota errors, city matching, bounds and atomic failure");
}
