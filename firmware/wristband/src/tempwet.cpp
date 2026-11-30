#include "tempwet.h"
static uint32_t lastDhtRead = 0;
DHT dht(DHTPIN, DHTTYPE);
float dht_temp = NAN;
float dht_humi = NAN;
void dht_init()
{
    dht.begin();
}
void dht_read_data()
{
    uint32_t now = millis();
    // 不足2秒直接跳过读取，不打印报错
    if(now - lastDhtRead < 2000) return;
    lastDhtRead = now;
    float h = dht.readHumidity();
    float t = dht.readTemperature();
    if (!isnan(h) && !isnan(t))
    {
        dht_humi = h;
        dht_temp = t;
    }
}
void refresh_screen2_dht()
{
    char buf[32];
    if (isnan(dht_temp) || isnan(dht_humi))
    {
        lv_label_set_text(ui_Label4, "-- ℃");
        lv_label_set_text(ui_Label5, "-- %");
    }
    else
    {
        snprintf(buf, sizeof(buf), "%.1f ℃", dht_temp);
        lv_label_set_text(ui_Label4, buf);
        snprintf(buf, sizeof(buf), "%.1f %%", dht_humi);
        lv_label_set_text(ui_Label5, buf);
    }
}