#pragma once
// Заглушка Preferences (NVS) для превью: данные хранятся в файле anagochi_sim_save.dat рядом с программой.
#include <stddef.h>
#include <stdint.h>
#include <map>
#include <string>
#include <vector>

void sim_prefs_clear();   // стереть все сохранения (клавиша R в превью)

class Preferences {
public:
  bool begin(const char *ns, bool readOnly = false);
  size_t getBytes(const char *key, void *buf, size_t len);
  size_t putBytes(const char *key, const void *buf, size_t len);
  bool getBool(const char *key, bool def = false);
  size_t putBool(const char *key, bool v);
private:
  std::string ns_;
};
