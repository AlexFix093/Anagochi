#pragma once
// Обновление прошивки по Wi-Fi (ArduinoOTA): кнопка CHECK UPDATES в настройках включает Wi-Fi,
// и в Arduino IDE в Tools > Port появляется сетевой порт "anagochi at 192.168.x.x".
// Wi-Fi включается только по кнопке и сам выключается через OTA_READY_MIN минут.
// Имя сети и пароли — в secrets.h (его нет в git; образец — secrets.example.h).
#include <stdint.h>

enum OtaState : uint8_t {
  OTA_OFF,          // Wi-Fi выключен
  OTA_NO_CONFIG,    // нет secrets.h — не знаем, к какой сети подключаться
  OTA_CONNECTING,   // подключаемся к Wi-Fi
  OTA_NO_WIFI,      // сеть не нашлась / не подключились за 20 с
  OTA_READY,        // ждём прошивку из Arduino IDE
  OTA_UPDATING,     // идёт запись (ota_progress — проценты)
  OTA_FAILED,       // загрузка прервалась (ждём снова)
};

void        ota_start();
void        ota_stop();
void        ota_loop();                    // вызывать в loop()
OtaState    ota_state();
int         ota_progress();                // 0..100 во время OTA_UPDATING
const char *ota_ip();                      // адрес платы в сети (в OTA_READY)
void        ota_set_before_update(void (*cb)());   // перед записью (сохранить питомца)
