#include "ui_priv.h"
#include "weather.h"
#include <stdio.h>

LV_FONT_DECLARE(weather_font);
static lv_obj_t *status_label, *data_label;
static lv_timer_t *timer;
static uint32_t shown_sequence=UINT32_MAX;
static bool shown_stale;

static void update(lv_timer_t *unused)
{
    (void)unused;
    weather_status_t s; weather_snapshot(&s);
    if (s.sequence==shown_sequence && s.stale==shown_stale) return;
    shown_sequence=s.sequence; shown_stale=s.stale;
    const char *status=!s.configured?"请在手机遥控页配置高德天气":s.busy?"正在更新天气...":
        s.error?"更新失败，请检查网络或手机上的错误码":s.stale?"上次数据，等待更新":"数据来源：高德天气";
    ui_set_text(status_label,status);
    char text[3072]; size_t used=0;
    if (s.has_data) {
        used=snprintf(text,sizeof(text),"%s %s\n%s  %s℃\n湿度 %s%%  %s风 %s级\n实况发布：%s\n预报发布：%s\n",
            s.data.province,s.data.city,s.data.weather,s.data.temperature,s.data.humidity,
            s.data.winddirection,s.data.windpower,s.data.reporttime,s.data.forecast_time);
        for (int i=0;i<s.data.day_count && used<sizeof(text);++i) {
            const weather_day_t *d=&s.data.days[i];
            used+=snprintf(text+used,sizeof(text)-used,"\n%s 星期%s\n白天 %s %s℃\n%s风 %s级\n夜间 %s %s℃\n%s风 %s级\n",
                d->date,d->week,d->dayweather,d->daytemp,d->daywind,d->daypower,
                d->nightweather,d->nighttemp,d->nightwind,d->nightpower);
        }
    } else snprintf(text,sizeof(text),"连接可上网的 Wi-Fi 后查询。\n手机配对后，在天气预报中填写\nWeb 服务 Key 和城市编码。\n\n每 30 分钟自动更新。\n手动刷新间隔至少 60 秒。");
    ui_set_text(data_label,text);
}
static void refresh(lv_event_t *event)
{
    (void)event;
    esp_err_t err=weather_refresh();
    shown_sequence=UINT32_MAX; update(NULL);
    if (err!=ESP_OK) ui_set_text(status_label,err==ESP_ERR_TIMEOUT?"请稍后刷新，间隔至少 60 秒":"请检查配置、网络或等待当前查询完成");
}
static void cleanup(lv_event_t *event)
{
    (void)event;
    if (timer) lv_timer_delete(timer);
    timer=NULL; status_label=NULL; data_label=NULL;
}
void ui_create_weather(void)
{
    ui_page_header("Weather");
    lv_obj_t *body=lv_obj_create(ui_root);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body,UI_MARGIN,UI_HEADER_H+8);
    lv_obj_set_size(body,ui_screen_w-2*UI_MARGIN,ui_screen_h-UI_HEADER_H-16);
    lv_obj_set_scroll_dir(body,LV_DIR_VER);
    lv_obj_add_event_cb(body,cleanup,LV_EVENT_DELETE,NULL);
    lv_obj_t *button=ui_button(body,"Refresh",100,32);
    lv_obj_add_event_cb(button,refresh,LV_EVENT_CLICKED,NULL);
    status_label=ui_label(body,"",14,UI_TEXT_MUTED);
    lv_obj_set_style_text_font(status_label,&weather_font,0);
    lv_obj_set_width(status_label,ui_screen_w-2*UI_MARGIN);
    lv_obj_set_pos(status_label,0,40);
    data_label=ui_label(body,"",14,UI_TEXT);
    lv_obj_set_style_text_font(data_label,&weather_font,0);
    lv_obj_set_style_text_line_space(data_label,5,0);
    lv_obj_set_width(data_label,ui_screen_w-2*UI_MARGIN);
    /* Two lines reserved for status in either orientation. */
    lv_obj_set_pos(data_label,0,88);
    shown_sequence=UINT32_MAX; update(NULL);
    timer=lv_timer_create(update,1000,NULL);
}
