#ifndef TEMPWET_H
#include "lvgl.h"
#include "ui.h"
#include <DHT.h>
#define DHTPIN 2
#define DHTTYPE DHT11
extern DHT dht;
extern float dht_temp;
extern float dht_humi;
void dht_init();
void dht_read_data();
void refresh_screen2_dht();
#endif