//============================================================================
//
//   Retron 77 - controllo delle frequenze (CPU, GPU, DRAM)
//
//   Aggiunta locale, non fa parte di Stella ufficiale.
//
//============================================================================

#include "R77Hardware.hxx"

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace {

const char* const SETTINGS_PATH = "/mnt/sys/settings";
const char* const SETTINGS_TMP  = "/mnt/sys/settings.new";
const char* const GPU_FREQ_PATH = "/sys/kernel/gpu/freq";
const char* const SECOND_BTN_PATH = "/sys/kernel/atarikey/second_button";
const char* const RAW_INPUT_PATH  = "/sys/kernel/atarikey/raw";
const char* const SDCARD_PATH   = "/dev/mmcblk0";

// Lo SPL sta a 8 KiB dall'inizio della scheda; la partizione comincia a
// 1 MiB, quindi c'e' spazio in mezzo e non si tocca nessun file.
const long  UBOOT_OFFSET   = 8 * 1024;
const size_t UBOOT_MAX_SIZE = 1016 * 1024;  // 1 MiB - 8 KiB

std::string trim(const std::string& s)
{
  const auto first = s.find_first_not_of(" \t\r\n");
  if(first == std::string::npos) return "";
  const auto last = s.find_last_not_of(" \t\r\n");
  return s.substr(first, last - first + 1);
}

bool writeSysfs(const std::string& path, const std::string& value)
{
  std::ofstream out(path);
  if(!out) return false;
  out << value << "\n";
  return out.good();
}

// Copia tenuta in caldo per applyClocksForPlaying: viene chiamata a ogni cambio
// di stato dell'emulatore, e rileggere il file dalla microSD ogni volta
// sarebbe uno spreco. save() la invalida.
R77Hardware::Config cached;
bool cacheValid = false;

int readInt(const std::string& path)
{
  std::ifstream in(path);
  if(!in) return 0;
  int value = 0;
  in >> value;
  return in.fail() ? 0 : value;
}

} // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
R77Hardware::Config R77Hardware::load()
{
  Config config;
  bool haveCpu = false, dontOverclock = false;

  std::ifstream in(SETTINGS_PATH);
  std::string line;

  while(std::getline(in, line))
  {
    const auto eq = line.find('=');
    if(eq == std::string::npos) continue;

    const std::string key = trim(line.substr(0, eq));
    const std::string val = trim(line.substr(eq + 1));

    if(key == "CPU_FREQ")       { config.cpuKHz  = std::atoi(val.c_str()); haveCpu = true; }
    else if(key == "CPU_IDLE")  { config.cpuIdleKHz = std::atoi(val.c_str()); }
    else if(key == "GPU_FREQ")  { config.gpuMHz  = std::atoi(val.c_str()); }
    else if(key == "DRAM_CLK")  { config.dramMHz = std::atoi(val.c_str()); }
    else if(key == "SECOND_BUTTON") { config.secondButton = std::atoi(val.c_str()); }
    else if(key == "DONT_OVERCLOCK") { dontOverclock = !val.empty(); }
  }

  // Chi ha gia' DONT_OVERCLOCK=1 sulla scheda deve ritrovarsi "OC spento".
  if(!haveCpu && dontOverclock)
    config.cpuKHz = CPU_STD_KHZ;

  if(config.cpuKHz  <= 0) config.cpuKHz  = CPU_OC_KHZ;
  // Zero e' una scelta valida: vuol dire "nei menu tieni la stessa del gioco".
  // Un valore assurdo invece si riporta al pavimento.
  if(config.cpuIdleKHz < 0 || (config.cpuIdleKHz > 0 && config.cpuIdleKHz < CPU_IDLE_KHZ))
    config.cpuIdleKHz = CPU_IDLE_KHZ;
  if(config.gpuMHz  <= 0) config.gpuMHz  = GPU_BOOT_MHZ;
  if(config.dramMHz <= 0) config.dramMHz = DRAM_STD_MHZ;
  if(config.secondButton < 0 || config.secondButton > 3)
    config.secondButton = SECOND_BUTTON_OFF;

  return config;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::save(const Config& config)
{
  // Si conservano tutte le righe che non sono nostre: il file e' dell'utente,
  // non nostro, e ci sono dentro cose come PASSWORD o DUMP_TO_SD.
  std::vector<std::string> keep;
  {
    std::ifstream in(SETTINGS_PATH);
    std::string line;
    while(std::getline(in, line))
    {
      const std::string t = trim(line);
      if(t.compare(0, 9,  "CPU_FREQ=") == 0) continue;
      // riga di una versione intermedia mai consegnata: si toglie e basta
      if(t.compare(0, 9,  "CPU_AUTO=") == 0) continue;
      if(t.compare(0, 9,  "CPU_IDLE=") == 0) continue;
      if(t.compare(0, 9,  "GPU_FREQ=") == 0) continue;
      if(t.compare(0, 9,  "DRAM_CLK=") == 0) continue;
      if(t.compare(0, 14, "SECOND_BUTTON=") == 0) continue;
      // DONT_OVERCLOCK verrebbe interpretato due volte: ora comanda CPU_FREQ
      if(t.compare(0, 15, "DONT_OVERCLOCK=") == 0) continue;
      keep.push_back(line);
    }
  }

  {
    std::ofstream out(SETTINGS_TMP, std::ios::trunc);
    if(!out) return false;

    for(const auto& line: keep)
      out << line << "\n";

    out << "CPU_FREQ=" << config.cpuKHz  << "\n";
    out << "CPU_IDLE=" << config.cpuIdleKHz << "\n";
    out << "GPU_FREQ=" << config.gpuMHz  << "\n";
    out << "DRAM_CLK=" << config.dramMHz << "\n";
    out << "SECOND_BUTTON=" << config.secondButton << "\n";

    if(!out.good()) return false;
  }

  const bool done = std::rename(SETTINGS_TMP, SETTINGS_PATH) == 0;

  // La copia tenuta in caldo da applyClocksForPlaying non vale piu'.
  if(done) cacheValid = false;

  return done;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int R77Hardware::benchFrames()
{
  std::ifstream in(SETTINGS_PATH);
  std::string line;

  while(std::getline(in, line))
  {
    const auto eq = line.find('=');
    if(eq == std::string::npos) continue;

    // Maiuscolo o minuscolo non deve fare differenza: e' un file che si
    // scrive a mano col Blocco note, e "bench=600" e' altrettanto sensato.
    std::string key = trim(line.substr(0, eq));
    for(auto& c: key) c = static_cast<char>(std::toupper(c));
    if(key != "BENCH") continue;

    const int frames = std::atoi(trim(line.substr(eq + 1)).c_str());
    return frames > 0 ? frames : 0;
  }

  return 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void R77Hardware::applyClocksForPlaying(bool playing)
{
  if(!cacheValid)
  {
    cached = load();
    cacheValid = true;
  }

  // Zero vuol dire "nei menu tieni le stesse del gioco": non si tocca niente.
  if(cached.cpuIdleKHz == CPU_IDLE_OFF) return;

  // Nei menu non si sale mai sopra la scelta da gioco: chi ha messo 912 per
  // stare fresco vuole 480 nei menu, non ritrovarsi piu' in alto di prima.
  applyCpu(playing ? cached.cpuKHz
                   : std::min(cached.cpuIdleKHz, cached.cpuKHz));

  // Stessa logica per la GPU. Nei menu non c'e' niente che la impegni, quindi
  // scende al gradino piu' basso previsto dal menu e risale appena riparte
  // l'emulazione. Anche qui non si supera mai la scelta da gioco.
  applyGpu(playing ? cached.gpuMHz
                   : std::min(GPU_IDLE_MHZ, cached.gpuMHz));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int R77Hardware::currentCpuKHz()
{
  return readInt("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int R77Hardware::currentGpuMHz()
{
  return readInt(GPU_FREQ_PATH);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int R77Hardware::currentTempC()
{
  // Il sensore e' appeso a un dispositivo di ingresso chiamato "sunxi-ths",
  // e il numero di quel dispositivo non e' fisso: sullo stesso bus ci sono
  // anche le due porte joystick. Quindi si cerca per nome.
  DIR* dir = opendir("/sys/class/input");
  if(dir == nullptr) return -1000;

  std::string tempPath;
  const struct dirent* entry = nullptr;

  while((entry = readdir(dir)) != nullptr)
  {
    if(std::strncmp(entry->d_name, "input", 5) != 0) continue;

    const std::string base = std::string("/sys/class/input/") + entry->d_name;
    std::ifstream nameFile(base + "/name");
    std::string name;

    if(nameFile && std::getline(nameFile, name) && trim(name) == "sunxi-ths")
    {
      tempPath = base + "/temperature";
      break;
    }
  }
  closedir(dir);

  if(tempPath.empty()) return -1000;

  // Il file elenca sei canali, uno per riga: "temperature[0]:46".
  // Si tiene il piu' caldo, scartando i valori non plausibili.
  std::ifstream in(tempPath);
  if(!in) return -1000;

  int hottest = -1000;
  std::string line;

  while(std::getline(in, line))
  {
    const auto colon = line.find(':');
    if(colon == std::string::npos) continue;

    const int value = std::atoi(line.substr(colon + 1).c_str());
    if(value > -40 && value < 150 && value > hottest)
      hottest = value;
  }

  return hottest;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::gpuControlAvailable()
{
  return access(GPU_FREQ_PATH, W_OK) == 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::secondButtonAvailable()
{
  return access(SECOND_BTN_PATH, W_OK) == 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::string R77Hardware::rawInput()
{
  std::ifstream in(RAW_INPUT_PATH);
  if(!in) return "";

  std::string line;
  std::getline(in, line);
  return trim(line);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::applySecondButton(int mode)
{
  if(mode < 0 || mode > 3 || !secondButtonAvailable()) return false;
  return writeSysfs(SECOND_BTN_PATH, std::to_string(mode));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::applyCpu(int kHz)
{
  if(kHz <= 0) return false;

  bool ok = false;
  const std::string value = std::to_string(kHz);

  // Tutti e quattro i core: il governor e' "userspace", quindi la frequenza
  // resta quella che scriviamo.
  for(int core = 0; core < 4; ++core)
  {
    std::ostringstream path;
    path << "/sys/devices/system/cpu/cpu" << core << "/cpufreq/scaling_setspeed";
    if(writeSysfs(path.str(), value))
      ok = true;
  }

  return ok;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::applyGpu(int mhz)
{
  if(mhz <= 0 || !gpuControlAvailable()) return false;
  return writeSysfs(GPU_FREQ_PATH, std::to_string(mhz));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::string R77Hardware::dramBlobPath(int mhz)
{
  std::ostringstream path;
  path << "/mnt/sys/uboot/uboot-" << mhz << "mhz.bin";

  struct stat st;
  if(stat(path.str().c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0)
    return "";

  return path.str();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::applyDram(int mhz, std::string& error)
{
  error.clear();

  const std::string blob = dramBlobPath(mhz);
  if(blob.empty())
  {
    error = "missing /mnt/sys/uboot/uboot-" + std::to_string(mhz) + "mhz.bin";
    return false;
  }

  // Si legge tutto in memoria: serve comunque per rileggere e confrontare.
  std::vector<char> image;
  {
    std::ifstream in(blob, std::ios::binary);
    if(!in) { error = "cannot read " + blob; return false; }
    image.assign(std::istreambuf_iterator<char>(in),
                 std::istreambuf_iterator<char>());
  }

  if(image.empty() || image.size() > UBOOT_MAX_SIZE)
  {
    error = "implausible SPL size";
    return false;
  }

  const int fd = open(SDCARD_PATH, O_RDWR | O_SYNC);
  if(fd < 0) { error = "cannot open the microSD"; return false; }

  bool ok = false;
  do
  {
    if(lseek(fd, UBOOT_OFFSET, SEEK_SET) != UBOOT_OFFSET)
    { error = "seek failed"; break; }

    const ssize_t written = write(fd, image.data(), image.size());
    if(written != static_cast<ssize_t>(image.size()))
    { error = "incomplete write"; break; }

    if(fsync(fd) != 0)
    { error = "fsync failed"; break; }

    // Rilettura di conferma: se qui non combacia, meglio saperlo adesso
    // che al prossimo avvio davanti a uno schermo nero.
    std::vector<char> check(image.size());
    if(lseek(fd, UBOOT_OFFSET, SEEK_SET) != UBOOT_OFFSET)
    { error = "seek back failed"; break; }

    if(read(fd, check.data(), check.size()) != static_cast<ssize_t>(check.size()))
    { error = "incomplete read back"; break; }

    if(std::memcmp(image.data(), check.data(), image.size()) != 0)
    { error = "read back does not match"; break; }

    ok = true;
  }
  while(false);

  close(fd);
  return ok;
}
