// FabGL Emulator - storage.
//
// The SD card and SPIFFS of the emulated board are folders of the Mac. ESP-IDF mounts them at paths like "/SD" or
// "/spiffs" that don't exist on the host: the file functions used by the library and the examples (fopen(), stat(),
// opendir(), remove()...) are redefined here. The program is linked statically with these definitions, so its own
// calls come here; the path is translated and the real libc function is called (dlsym(RTLD_NEXT)).
// Functions working on FILE * or file descriptors need no translation.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <dlfcn.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/mount.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

#include "esp_vfs_fat.h"
#include "esp_spiffs.h"
#include "ff.h"
#include "esp_log.h"
#include "emu_internal.h"


namespace {

std::mutex                         s_mutex;
std::map<std::string, std::string> s_mounts;      // mount path -> host folder
std::string                        s_fatMount;    // mount path of the SD card ("0:")
std::string                        s_spiffsMount;


void makeDirs(std::string const & path)
{
  std::string p;
  size_t pos = 0;
  while ((pos = path.find('/', pos + 1)) != std::string::npos) {
    p = path.substr(0, pos);
    ::mkdir(p.c_str(), 0755);
  }
  ::mkdir(path.c_str(), 0755);
}


// translates an emulated path, returns the original pointer when no mount point matches
struct HostPath {
  std::string buf;
  char const * path;

  HostPath(char const * p) : path(p)
  {
    if (!p || p[0] != '/')
      return;
    std::lock_guard<std::mutex> lock(s_mutex);
    for (auto const & m : s_mounts) {
      size_t len = m.first.size();
      if (strncmp(p, m.first.c_str(), len) == 0 && (p[len] == 0 || p[len] == '/')) {
        buf  = m.second + (p + len);
        path = buf.c_str();
        return;
      }
    }
  }
  operator char const * () const { return path; }
};


template <typename F> F real(char const * name)
{
  static_assert(sizeof(F) == sizeof(void *));
  return (F) dlsym(RTLD_NEXT, name);
}


bool hostStatfs(std::string const & mount, uint64_t * total, uint64_t * freeBytes)
{
  std::string folder;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    auto it = s_mounts.find(mount);
    if (it == s_mounts.end())
      return false;
    folder = it->second;
  }
  struct statfs s;
  if (::statfs(folder.c_str(), &s) != 0)
    return false;
  *total     = (uint64_t) s.f_blocks * s.f_bsize;
  *freeBytes = (uint64_t) s.f_bavail * s.f_bsize;
  return true;
}

} // anonymous namespace


///////////////////////////////////////////////////////////////////////////////////////////////////
// mount table

void emu_vfs_mount(const char * mountPath, const char * hostFolder)
{
  makeDirs(hostFolder);
  std::lock_guard<std::mutex> lock(s_mutex);
  std::string m = mountPath;
  while (m.size() > 1 && m.back() == '/')
    m.pop_back();
  s_mounts[m] = hostFolder;
}


void emu_vfs_unmount(const char * mountPath)
{
  std::lock_guard<std::mutex> lock(s_mutex);
  s_mounts.erase(mountPath);
}


const char * emu_vfs_hostFolder(const char * kind)
{
  static std::string sd, spiffs;
  if (strcmp(kind, "SD") == 0) {
    sd = emu_config().sdFolder;
    return sd.c_str();
  }
  spiffs = emu_config().dataFolder + "/spiffs";
  return spiffs.c_str();
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// SD card (SDSPI + FAT)

static sdmmc_card_t s_card;

esp_err_t esp_vfs_fat_sdspi_mount(const char * base_path, const sdmmc_host_t * host_config_input, const sdspi_device_config_t * slot_config,
                                  const esp_vfs_fat_mount_config_t * mount_config, sdmmc_card_t ** out_card)
{
  emu_vfs_mount(base_path, emu_vfs_hostFolder("SD"));
  s_fatMount = base_path;
  memset(&s_card, 0, sizeof(s_card));
  strcpy(s_card.csd.name, "EMUSD");
  s_card.csd.sector_size = 512;
  s_card.csd.capacity    = 0x1000000;   // 8 GB
  if (out_card)
    *out_card = &s_card;
  emu_setStatus(emulink::STATUS_SDCARD, true);
  return ESP_OK;
}


esp_err_t esp_vfs_fat_sdcard_unmount(const char * base_path, sdmmc_card_t * card)
{
  emu_vfs_unmount(base_path);
  s_fatMount.clear();
  emu_setStatus(emulink::STATUS_SDCARD, false);
  return ESP_OK;
}


// the SD card is a folder of the Mac: never erase it
esp_err_t esp_vfs_fat_sdcard_format(const char * base_path, sdmmc_card_t * card)
{
  ESP_LOGW("emu", "SD card format request ignored (the SD card is a folder of the host)");
  return ESP_OK;
}


esp_err_t esp_vfs_fat_info(const char * base_path, uint64_t * out_total_bytes, uint64_t * out_free_bytes)
{
  return hostStatfs(base_path, out_total_bytes, out_free_bytes) ? ESP_OK : ESP_FAIL;
}


FRESULT f_getfree(const TCHAR * path, DWORD * nclst, FATFS ** fatfs)
{
  static FATFS fs;
  uint64_t total, freeBytes;
  if (s_fatMount.empty() || !hostStatfs(s_fatMount, &total, &freeBytes))
    return FR_NOT_READY;
  // 32 KB clusters, limited to the 2 TB a FAT32 volume can address
  constexpr uint64_t CLUSTER = 32768;
  total     = std::min<uint64_t>(total, 0x0FFFFFF0ULL * CLUSTER);
  freeBytes = std::min(freeBytes, total);
  fs.fs_type  = 3;
  fs.pdrv     = 0;
  fs.ssize    = 512;
  fs.csize    = CLUSTER / 512;
  fs.n_fatent = (DWORD) (total / CLUSTER) + 2;
  *nclst = (DWORD) (freeBytes / CLUSTER);
  *fatfs = &fs;
  return FR_OK;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// SPIFFS

esp_err_t esp_vfs_spiffs_register(const esp_vfs_spiffs_conf_t * conf)
{
  emu_vfs_mount(conf->base_path, emu_vfs_hostFolder("spiffs"));
  s_spiffsMount = conf->base_path;
  return ESP_OK;
}


esp_err_t esp_vfs_spiffs_unregister(const char * partition_label)
{
  if (!s_spiffsMount.empty())
    emu_vfs_unmount(s_spiffsMount.c_str());
  s_spiffsMount.clear();
  return ESP_OK;
}


bool esp_spiffs_mounted(const char * partition_label)
{
  return !s_spiffsMount.empty();
}


// deletes the files of the SPIFFS folder (it belongs to the emulator, not to the user)
esp_err_t esp_spiffs_format(const char * partition_label)
{
  std::string folder = emu_vfs_hostFolder("spiffs");
  if (auto d = real<DIR*(*)(const char*)>("opendir")(folder.c_str())) {
    while (auto e = readdir(d))
      if (e->d_type == DT_REG)
        real<int(*)(const char*)>("unlink")((folder + "/" + e->d_name).c_str());
    closedir(d);
  }
  return ESP_OK;
}


// the partition of the examples is 1 or 2 MB: report 1.9 MB
esp_err_t esp_spiffs_info(const char * partition_label, size_t * total_bytes, size_t * used_bytes)
{
  std::string folder = emu_vfs_hostFolder("spiffs");
  size_t used = 0;
  if (auto d = real<DIR*(*)(const char*)>("opendir")(folder.c_str())) {
    while (auto e = readdir(d)) {
      struct stat st;
      if (e->d_type == DT_REG && real<int(*)(const char*, struct stat*)>("stat")((folder + "/" + e->d_name).c_str(), &st) == 0)
        used += st.st_size;
    }
    closedir(d);
  }
  *total_bytes = 1920 * 1024;
  *used_bytes  = std::min(used, *total_bytes);
  return ESP_OK;
}


///////////////////////////////////////////////////////////////////////////////////////////////////
// libc file functions with path translation

extern "C" {

FILE * fopen(const char * __restrict path, const char * __restrict mode)
{
  static auto f = real<FILE*(*)(const char*, const char*)>("fopen");
  return f(HostPath(path), mode);
}

FILE * freopen(const char * __restrict path, const char * __restrict mode, FILE * __restrict stream)
{
  static auto f = real<FILE*(*)(const char*, const char*, FILE*)>("freopen");
  return f(HostPath(path), mode, stream);
}

int open(const char * path, int flags, ...)
{
  static auto f = real<int(*)(const char*, int, ...)>("open");
  int mode = 0;
  if (flags & O_CREAT) {
    va_list ap;
    va_start(ap, flags);
    mode = va_arg(ap, int);
    va_end(ap);
  }
  return f(HostPath(path), flags, mode);
}

DIR * opendir(const char * path)
{
  static auto f = real<DIR*(*)(const char*)>("opendir");
  return f(HostPath(path));
}

int stat(const char * path, struct stat * buf)
{
  static auto f = real<int(*)(const char*, struct stat*)>("stat");
  return f(HostPath(path), buf);
}

int lstat(const char * path, struct stat * buf)
{
  static auto f = real<int(*)(const char*, struct stat*)>("lstat");
  return f(HostPath(path), buf);
}

int mkdir(const char * path, mode_t mode)
{
  static auto f = real<int(*)(const char*, mode_t)>("mkdir");
  return f(HostPath(path), mode);
}

int rmdir(const char * path)
{
  static auto f = real<int(*)(const char*)>("rmdir");
  return f(HostPath(path));
}

int unlink(const char * path)
{
  static auto f = real<int(*)(const char*)>("unlink");
  return f(HostPath(path));
}

int remove(const char * path)
{
  static auto f = real<int(*)(const char*)>("remove");
  return f(HostPath(path));
}

int rename(const char * oldPath, const char * newPath)
{
  static auto f = real<int(*)(const char*, const char*)>("rename");
  return f(HostPath(oldPath), HostPath(newPath));
}

int truncate(const char * path, off_t length)
{
  static auto f = real<int(*)(const char*, off_t)>("truncate");
  return f(HostPath(path), length);
}

int access(const char * path, int mode)
{
  static auto f = real<int(*)(const char*, int)>("access");
  return f(HostPath(path), mode);
}

int utime(const char * path, const struct utimbuf * times)
{
  static auto f = real<int(*)(const char*, const struct utimbuf*)>("utime");
  return f(HostPath(path), times);
}

} // extern "C"
