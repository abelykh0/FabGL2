// FabGL Emulator - NVS.
//
// The non volatile storage of the emulated board is a file of the host: <data folder>/nvs.bin, one per example.
// Entries are kept in memory and the file is rewritten at every commit (and at every set, the examples don't always
// commit). File format: "FNVS" + records { ns len, ns, key len, key, type, value len (u32), value }.

#include <stdio.h>
#include <string.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "nvs.h"
#include "nvs_flash.h"
#include "emu_internal.h"


namespace {

struct Entry {
  nvs_type_t           type;
  std::vector<uint8_t> value;
};

using Namespace = std::map<std::string, Entry>;

std::recursive_mutex             s_mutex;
std::map<std::string, Namespace> s_data;
bool                             s_initDone = false;
std::map<nvs_handle_t, std::pair<std::string, bool>> s_handles;   // handle -> namespace, writable
nvs_handle_t                     s_nextHandle = 1;


std::string fileName()
{
  return emu_config().dataFolder + "/nvs.bin";
}


void load()
{
  s_data.clear();
  FILE * f = fopen(fileName().c_str(), "rb");
  if (!f)
    return;
  char magic[4];
  if (fread(magic, 1, 4, f) == 4 && memcmp(magic, "FNVS", 4) == 0) {
    auto readStr = [&](std::string & s) {
      uint8_t len;
      if (fread(&len, 1, 1, f) != 1)
        return false;
      s.resize(len);
      return len == 0 || fread(s.data(), 1, len, f) == len;
    };
    while (true) {
      std::string ns, key;
      uint8_t  type;
      uint32_t len;
      if (!readStr(ns) || !readStr(key) || fread(&type, 1, 1, f) != 1 || fread(&len, 4, 1, f) != 1 || len > 0x100000)
        break;
      Entry e;
      e.type = (nvs_type_t) type;
      e.value.resize(len);
      if (len && fread(e.value.data(), 1, len, f) != len)
        break;
      s_data[ns][key] = std::move(e);
    }
  }
  fclose(f);
}


void save()
{
  std::string tmp = fileName() + ".tmp";
  FILE * f = fopen(tmp.c_str(), "wb");
  if (!f)
    return;
  fwrite("FNVS", 1, 4, f);
  for (auto const & ns : s_data)
    for (auto const & kv : ns.second) {
      uint8_t l = ns.first.size();
      fwrite(&l, 1, 1, f);
      fwrite(ns.first.data(), 1, l, f);
      l = kv.first.size();
      fwrite(&l, 1, 1, f);
      fwrite(kv.first.data(), 1, l, f);
      uint8_t  type = kv.second.type;
      uint32_t len  = kv.second.value.size();
      fwrite(&type, 1, 1, f);
      fwrite(&len, 4, 1, f);
      fwrite(kv.second.value.data(), 1, len, f);
    }
  fclose(f);
  rename(tmp.c_str(), fileName().c_str());
}


esp_err_t checkKey(const char * key)
{
  if (!key || strlen(key) == 0 || strlen(key) > 15)
    return ESP_ERR_NVS_INVALID_NAME;
  return ESP_OK;
}


esp_err_t setValue(nvs_handle_t handle, const char * key, nvs_type_t type, void const * value, size_t len)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  auto h = s_handles.find(handle);
  if (h == s_handles.end())
    return ESP_ERR_NVS_INVALID_HANDLE;
  if (!h->second.second)
    return ESP_ERR_NVS_READ_ONLY;
  if (auto r = checkKey(key))
    return r;
  if (type == NVS_TYPE_BLOB && len > 508000)
    return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  Entry e;
  e.type = type;
  e.value.assign((uint8_t const *) value, (uint8_t const *) value + len);
  s_data[h->second.first][key] = std::move(e);
  save();
  return ESP_OK;
}


Entry const * findEntry(nvs_handle_t handle, const char * key, esp_err_t * err)
{
  auto h = s_handles.find(handle);
  if (h == s_handles.end()) {
    *err = ESP_ERR_NVS_INVALID_HANDLE;
    return nullptr;
  }
  auto ns = s_data.find(h->second.first);
  if (ns == s_data.end() || !key) {
    *err = ESP_ERR_NVS_NOT_FOUND;
    return nullptr;
  }
  auto kv = ns->second.find(key);
  if (kv == ns->second.end()) {
    *err = ESP_ERR_NVS_NOT_FOUND;
    return nullptr;
  }
  *err = ESP_OK;
  return &kv->second;
}


template <typename T>
esp_err_t getInt(nvs_handle_t handle, const char * key, nvs_type_t type, T * out)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  esp_err_t err;
  auto e = findEntry(handle, key, &err);
  if (!e)
    return err;
  if (e->type != type || e->value.size() != sizeof(T))
    return ESP_ERR_NVS_TYPE_MISMATCH;
  memcpy(out, e->value.data(), sizeof(T));
  return ESP_OK;
}


esp_err_t getVar(nvs_handle_t handle, const char * key, nvs_type_t type, void * out, size_t * length)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  esp_err_t err;
  auto e = findEntry(handle, key, &err);
  if (!e)
    return err;
  if (e->type != type)
    return ESP_ERR_NVS_TYPE_MISMATCH;
  size_t size = e->value.size();
  if (!out) {
    *length = size;
    return ESP_OK;
  }
  if (*length < size) {
    *length = size;
    return ESP_ERR_NVS_INVALID_LENGTH;
  }
  memcpy(out, e->value.data(), size);
  *length = size;
  return ESP_OK;
}

} // anonymous namespace


esp_err_t nvs_flash_init(void)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  if (!s_initDone) {
    load();
    s_initDone = true;
  }
  return ESP_OK;
}


esp_err_t nvs_flash_erase(void)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  s_data.clear();
  save();
  return ESP_OK;
}


esp_err_t nvs_flash_deinit(void)
{
  return ESP_OK;
}


esp_err_t nvs_open(const char * namespace_name, nvs_open_mode_t open_mode, nvs_handle_t * out_handle)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  if (!s_initDone)
    return ESP_ERR_NVS_NOT_INITIALIZED;
  if (!namespace_name || strlen(namespace_name) == 0 || strlen(namespace_name) > 15)
    return ESP_ERR_NVS_INVALID_NAME;
  if (open_mode == NVS_READONLY && s_data.find(namespace_name) == s_data.end())
    return ESP_ERR_NVS_NOT_FOUND;
  *out_handle = s_nextHandle++;
  s_handles[*out_handle] = { namespace_name, open_mode == NVS_READWRITE };
  return ESP_OK;
}


void nvs_close(nvs_handle_t handle)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  s_handles.erase(handle);
}


esp_err_t nvs_commit(nvs_handle_t handle)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  if (s_handles.find(handle) == s_handles.end())
    return ESP_ERR_NVS_INVALID_HANDLE;
  save();
  return ESP_OK;
}


esp_err_t nvs_erase_key(nvs_handle_t handle, const char * key)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  esp_err_t err;
  if (!findEntry(handle, key, &err))
    return err;
  s_data[s_handles[handle].first].erase(key);
  save();
  return ESP_OK;
}


esp_err_t nvs_erase_all(nvs_handle_t handle)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  auto h = s_handles.find(handle);
  if (h == s_handles.end())
    return ESP_ERR_NVS_INVALID_HANDLE;
  s_data.erase(h->second.first);
  save();
  return ESP_OK;
}


esp_err_t nvs_find_key(nvs_handle_t handle, const char * key, nvs_type_t * out_type)
{
  std::lock_guard<std::recursive_mutex> lock(s_mutex);
  esp_err_t err;
  auto e = findEntry(handle, key, &err);
  if (e && out_type)
    *out_type = e->type;
  return err;
}


esp_err_t nvs_set_i8 (nvs_handle_t h, const char * k, int8_t v)   { return setValue(h, k, NVS_TYPE_I8,  &v, sizeof(v)); }
esp_err_t nvs_set_u8 (nvs_handle_t h, const char * k, uint8_t v)  { return setValue(h, k, NVS_TYPE_U8,  &v, sizeof(v)); }
esp_err_t nvs_set_i16(nvs_handle_t h, const char * k, int16_t v)  { return setValue(h, k, NVS_TYPE_I16, &v, sizeof(v)); }
esp_err_t nvs_set_u16(nvs_handle_t h, const char * k, uint16_t v) { return setValue(h, k, NVS_TYPE_U16, &v, sizeof(v)); }
esp_err_t nvs_set_i32(nvs_handle_t h, const char * k, int32_t v)  { return setValue(h, k, NVS_TYPE_I32, &v, sizeof(v)); }
esp_err_t nvs_set_u32(nvs_handle_t h, const char * k, uint32_t v) { return setValue(h, k, NVS_TYPE_U32, &v, sizeof(v)); }
esp_err_t nvs_set_i64(nvs_handle_t h, const char * k, int64_t v)  { return setValue(h, k, NVS_TYPE_I64, &v, sizeof(v)); }
esp_err_t nvs_set_u64(nvs_handle_t h, const char * k, uint64_t v) { return setValue(h, k, NVS_TYPE_U64, &v, sizeof(v)); }

esp_err_t nvs_set_str(nvs_handle_t h, const char * k, const char * v)
{
  if (!v)
    return ESP_ERR_INVALID_ARG;
  return setValue(h, k, NVS_TYPE_STR, v, strlen(v) + 1);
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char * k, const void * v, size_t len)
{
  return setValue(h, k, NVS_TYPE_BLOB, v, len);
}

esp_err_t nvs_get_i8 (nvs_handle_t h, const char * k, int8_t * v)   { return getInt(h, k, NVS_TYPE_I8,  v); }
esp_err_t nvs_get_u8 (nvs_handle_t h, const char * k, uint8_t * v)  { return getInt(h, k, NVS_TYPE_U8,  v); }
esp_err_t nvs_get_i16(nvs_handle_t h, const char * k, int16_t * v)  { return getInt(h, k, NVS_TYPE_I16, v); }
esp_err_t nvs_get_u16(nvs_handle_t h, const char * k, uint16_t * v) { return getInt(h, k, NVS_TYPE_U16, v); }
esp_err_t nvs_get_i32(nvs_handle_t h, const char * k, int32_t * v)  { return getInt(h, k, NVS_TYPE_I32, v); }
esp_err_t nvs_get_u32(nvs_handle_t h, const char * k, uint32_t * v) { return getInt(h, k, NVS_TYPE_U32, v); }
esp_err_t nvs_get_i64(nvs_handle_t h, const char * k, int64_t * v)  { return getInt(h, k, NVS_TYPE_I64, v); }
esp_err_t nvs_get_u64(nvs_handle_t h, const char * k, uint64_t * v) { return getInt(h, k, NVS_TYPE_U64, v); }

esp_err_t nvs_get_str(nvs_handle_t h, const char * k, char * v, size_t * len)
{
  return getVar(h, k, NVS_TYPE_STR, v, len);
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char * k, void * v, size_t * len)
{
  return getVar(h, k, NVS_TYPE_BLOB, v, len);
}
