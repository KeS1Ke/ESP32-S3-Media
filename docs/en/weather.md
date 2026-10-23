# Amap weather

The ESP queries Amap directly over verified HTTPS; no backend server is needed. Open **Setting → Weather**, or pair your phone and expand **天气预报 · 高德天气**. Enter an Amap **Web service** Key (32 hexadecimal characters) and a six-digit **adcode** from the official city list. An empty Key retains the saved Key when changing city. The phone can also open the device weather page.

Live conditions include city/province, temperature, humidity, weather, wind and report time. Forecasts display the returned 1–4 days, including day/night conditions, temperature and wind. Both views share a RAM cache; configuration persists in NVS. The weather service starts only when Setting is enabled at boot. No SD card is required; an embedded OFL font covers GB2312 Chinese characters (rare place names outside this set may be missing).

Automatic refresh runs every 30 minutes. Each refresh makes two requests, separated by at least 1.1 seconds; manual refresh has a 60-second cooldown. This is approximately 96 provider requests/day for one continuously online device without manual actions. Phone polling reads the cache only. Startup/reconnection is detected within approximately one minute. API/network failures retain and mark the previous complete snapshot; failures do not trigger rapid retries. Report timestamps remain visible. Changing configuration or clearing it invalidates older in-flight results.

Free quota, access requirements and QPS depend on the current Amap account. Check the console; the firmware does not activate paid services. Keys are never returned in snapshots or stored in browser storage. LAN phone control uses the existing authenticated HTTP interface; this change does not add NVS encryption.

Production parser, worker, authenticated HTTP and browser tests pass, together with the ESP-IDF 5.5.5 firmware build. Live API calls with a real Key, hardware UI and sustained concurrent media use remain unverified. See the [Chinese setup and troubleshooting guide](../天气预报.md).

Sources: [weather API](https://lbs.amap.com/api/webservice/guide/api/weatherinfo), [quota/QPS](https://lbs.amap.com/api/webservice/guide/tools/flowlevel), [city codes](https://lbs.amap.com/api/webservice/download).
