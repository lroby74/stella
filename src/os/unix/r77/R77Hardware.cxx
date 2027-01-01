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
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <zlib.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>

// Un banco di prova puo' metterci davanti una console finta
#ifndef R77_ROOT
  #define R77_ROOT ""
#endif

namespace {

const char* const SETTINGS_PATH = "/mnt/sys/settings";
const char* const SETTINGS_TMP  = "/mnt/sys/settings.new";
const char* const GPU_FREQ_PATH = R77_ROOT "/sys/kernel/gpu/freq";
const char* const SECOND_BTN_PATH = R77_ROOT "/sys/kernel/atarikey/second_button";
const char* const RAW_INPUT_PATH  = R77_ROOT "/sys/kernel/atarikey/raw";
const char* const INPUT_PATH    = R77_ROOT "/sys/class/input";
const char* const SDCARD_PATH   = R77_ROOT "/dev/mmcblk0";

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

// Il valore di una riga del file, come lo legge lo script di avvio: quello che
// sta fra le virgolette, oppure tutto fino a un eventuale commento.
std::string valueOf(const std::string& s)
{
  const std::string v = trim(s);

  if(!v.empty() && (v.front() == '"' || v.front() == '\''))
  {
    const auto end = v.find(v.front(), 1);
    if(end != std::string::npos)
      return v.substr(1, end - 1);
  }
  for(size_t i = 1; i < v.size(); ++i)
    if(v[i] == '#' && (v[i - 1] == ' ' || v[i - 1] == '\t'))
      return trim(v.substr(0, i));
  return v;
}

// Al massimo sette cifre, come nello script di avvio: di piu' non serve, e un
// numero che non sta in un int non arriva a chi lo usa.
bool isNumber(const std::string& s)
{
  return !s.empty() && s.size() <= 7 &&
         s.find_first_not_of("0123456789") == std::string::npos;
}

// Scrive un file intero, fino alla scheda. L'errore di una scheda piena arriva
// solo quando i dati escono dalla memoria: finche' non si e' chiuso il file
// non si sa niente.
bool writeWhole(const char* path, const std::string& text)
{
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) return false;

  size_t done = 0;
  while(done < text.size())
  {
    const ssize_t n = write(fd, text.data() + done, text.size() - done);
    if(n <= 0) break;
    done += static_cast<size_t>(n);
  }
  const bool ok = done == text.size() && fsync(fd) == 0;
  return close(fd) == 0 && ok;
}

// Un file di avvio e' fatto di due pezzi: lo SPL, con l'intestazione che cerca
// la ROM del processore ("eGON.BT0", somma di controllo, misura), e a 32 KiB
// U-Boot nel suo formato, con due CRC. Se uno non torna, la console non parte.
bool validBootImage(const std::vector<char>& image)
{
  constexpr size_t UBOOT_IN_IMAGE = 32 * 1024, HEADER = 64;
  const auto* const b = reinterpret_cast<const unsigned char*>(image.data());
  const auto le32 = [b](size_t i) {
    return static_cast<uint32_t>(b[i]) | static_cast<uint32_t>(b[i + 1]) << 8 |
           static_cast<uint32_t>(b[i + 2]) << 16 | static_cast<uint32_t>(b[i + 3]) << 24;
  };
  const auto be32 = [b](size_t i) {
    return static_cast<uint32_t>(b[i]) << 24 | static_cast<uint32_t>(b[i + 1]) << 16 |
           static_cast<uint32_t>(b[i + 2]) << 8 | static_cast<uint32_t>(b[i + 3]);
  };

  if(image.size() < UBOOT_IN_IMAGE + HEADER || std::memcmp(b + 4, "eGON.BT0", 8) != 0)
    return false;

  const uint32_t splSize = le32(16);
  if(splSize < 1024 || splSize > UBOOT_IN_IMAGE || splSize % 4 != 0)
    return false;
  uint32_t sum = 0x5F0A6C39;              // sta al posto della somma stessa
  for(size_t i = 0; i < splSize; i += 4)
    if(i != 12)
      sum += le32(i);
  if(sum != le32(12))
    return false;

  const unsigned char* const u = b + UBOOT_IN_IMAGE;
  unsigned char header[HEADER];
  std::memcpy(header, u, HEADER);
  std::memset(header + 4, 0, 4);          // il suo CRC e' fatto con questi a zero
  const uint32_t size = be32(UBOOT_IN_IMAGE + 12);
  return be32(UBOOT_IN_IMAGE) == 0x27051956 &&
         crc32(0, header, HEADER) == be32(UBOOT_IN_IMAGE + 4) &&
         size <= image.size() - UBOOT_IN_IMAGE - HEADER &&
         crc32(0, u + HEADER, size) == be32(UBOOT_IN_IMAGE + 24);
}

// Legge dalla scheda, non dalla copia che il kernel ne tiene in memoria.
bool readBack(int fd, std::vector<char>& data)
{
  ioctl(fd, BLKFLSBUF, 0);
  posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
  if(lseek(fd, UBOOT_OFFSET, SEEK_SET) != UBOOT_OFFSET) return false;

  size_t done = 0;
  while(done < data.size())
  {
    const ssize_t n = read(fd, data.data() + done, data.size() - done);
    if(n <= 0) return false;
    done += static_cast<size_t>(n);
  }
  return true;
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

// La scheda com'e' rimasta dopo l'ultima scrittura della DRAM in questa
// accensione: la frequenza che c'e' davvero, anche se il file delle
// impostazioni non si e' potuto scrivere (zero: quella del file), e se l'avvio
// e' rimasto a meta'.
int  writtenDram = 0;
bool bootIsBroken = false;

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
    const std::string val = valueOf(line.substr(eq + 1));

    if(key == "DONT_OVERCLOCK")
    {
      dontOverclock = !val.empty() && val != "0";
      continue;
    }

    // Una riga vuota, con dentro altro ("912 MHz", "veloce") o fuori misura (uno
    // zero di troppo: il kernel salirebbe al massimo) vale come assente, e resta
    // il valore di prima. Lo script di avvio fa lo stesso.
    if(!isNumber(val)) continue;
    const int number = std::atoi(val.c_str());
    const auto set = [number](int& value, int low, int high) {
      const bool good = number >= low && number <= high;
      if(good) value = number;
      return good;
    };

    if(key == "CPU_FREQ")
      haveCpu = set(config.cpuKHz, CPU_IDLE_KHZ, CPU_OC_KHZ) || haveCpu;
    else if(key == "CPU_IDLE")
    {
      // Zero e' una scelta valida: vuol dire "nei menu tieni la stessa del gioco"
      if(!set(config.cpuIdleKHz, CPU_IDLE_KHZ, CPU_OC_KHZ))
        set(config.cpuIdleKHz, CPU_IDLE_OFF, CPU_IDLE_OFF);
    }
    else if(key == "GPU_FREQ")      set(config.gpuMHz, GPU_IDLE_MHZ, GPU_MAX_MHZ);
    else if(key == "DRAM_CLK")      set(config.dramMHz, 1, 999);
    else if(key == "SECOND_BUTTON") set(config.secondButton, SECOND_BUTTON_OFF, 3);
  }

  // Chi ha gia' DONT_OVERCLOCK=1 sulla scheda deve ritrovarsi "OC spento".
  if(!haveCpu && dontOverclock)
    config.cpuKHz = CPU_STD_KHZ;

  if(writtenDram > 0)
    config.dramMHz = writtenDram;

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
      // Le nostre si riscrivono qui sotto, anche quelle battute a mano con gli
      // spazi attorno all'uguale. CPU_AUTO e' di una versione intermedia mai
      // consegnata; DONT_OVERCLOCK non serve piu': ora comanda CPU_FREQ.
      const auto eq = line.find('=');
      const std::string key = eq == std::string::npos ? "" : trim(line.substr(0, eq));
      if(key == "CPU_FREQ" || key == "CPU_AUTO" || key == "CPU_IDLE" ||
         key == "GPU_FREQ" || key == "DRAM_CLK" || key == "SECOND_BUTTON" ||
         key == "DONT_OVERCLOCK")
        continue;
      keep.push_back(line);
    }
  }

  std::ostringstream out;

  for(const auto& line: keep)
    out << line << "\n";

  out << "CPU_FREQ=" << config.cpuKHz  << "\n";
  out << "CPU_IDLE=" << config.cpuIdleKHz << "\n";
  out << "GPU_FREQ=" << config.gpuMHz  << "\n";
  out << "DRAM_CLK=" << config.dramMHz << "\n";
  out << "SECOND_BUTTON=" << config.secondButton << "\n";

  // Il file buono si sostituisce solo con uno che e' arrivato intero sulla
  // scheda: a scheda piena si perderebbero anche le righe dell'utente.
  if(!writeWhole(SETTINGS_TMP, out.str()))
  {
    std::remove(SETTINGS_TMP);
    return false;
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

    const std::string val = valueOf(line.substr(eq + 1));
    return isNumber(val) ? std::atoi(val.c_str()) : 0;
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

  // Zero vuol dire "nei menu tieni le stesse del gioco".
  const bool full = playing || cached.cpuIdleKHz == CPU_IDLE_OFF;

  // Nei menu non si sale mai sopra la scelta da gioco: chi ha messo 912 per
  // stare fresco vuole 480 nei menu, non ritrovarsi piu' in alto di prima.
  int cpu = full ? cached.cpuKHz : std::min(cached.cpuIdleKHz, cached.cpuKHz);

  // Stessa logica per la GPU. Nei menu non c'e' niente che la impegni, quindi
  // scende al gradino piu' basso previsto dal menu e risale appena riparte
  // l'emulazione. Anche qui non si supera mai la scelta da gioco.
  int gpu = full ? cached.gpuMHz : std::min(GPU_IDLE_MHZ, cached.gpuMHz);

  // Finche' non comincia un gioco non si va oltre le frequenze con cui la
  // console si accende: una scelta che la blocca si deve poter cambiare dal
  // lanciatore, anche con "same as game", senza portare la scheda su un PC.
  static bool played = false;
  played = played || playing;
  if(!played)
  {
    cpu = std::min(cpu, CPU_DEFAULT_KHZ);
    gpu = std::min(gpu, GPU_BOOT_MHZ);
  }

  applyCpu(cpu);
  applyGpu(gpu);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int R77Hardware::currentCpuKHz()
{
  return readInt(R77_ROOT "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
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
  // anche le due porte joystick. Quindi si cerca per nome, una volta sola: dopo
  // non si sposta, e questa funzione si chiama di continuo.
  static std::string tempPath;

  if(tempPath.empty())
  {
    DIR* dir = opendir(INPUT_PATH);
    if(dir == nullptr) return -1000;

    const struct dirent* entry = nullptr;

    while((entry = readdir(dir)) != nullptr)
    {
      if(std::strncmp(entry->d_name, "input", 5) != 0) continue;

      const std::string base = std::string(INPUT_PATH) + "/" + entry->d_name;
      std::ifstream nameFile(base + "/name");
      std::string name;

      if(nameFile && std::getline(nameFile, name) && trim(name) == "sunxi-ths")
      {
        tempPath = base + "/temperature";
        break;
      }
    }
    closedir(dir);
  }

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
    path << R77_ROOT "/sys/devices/system/cpu/cpu" << core << "/cpufreq/scaling_setspeed";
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
    error = "no file for " + std::to_string(mhz) + " MHz";
    return false;
  }

  // Si legge tutto in memoria: serve comunque per rileggere e confrontare.
  std::vector<char> image;
  {
    std::ifstream in(blob, std::ios::binary);
    if(!in) { error = "cannot read the file"; return false; }
    image.assign(std::istreambuf_iterator<char>(in),
                 std::istreambuf_iterator<char>());
  }

  if(image.size() > UBOOT_MAX_SIZE || !validBootImage(image))
  {
    error = "the file is damaged";
    return false;
  }

  const int fd = open(SDCARD_PATH, O_RDWR | O_SYNC);
  if(fd < 0) { error = "cannot open the microSD"; return false; }

  // Quello che c'e' adesso, per rimetterlo se la scrittura va male: finche' la
  // console e' accesa c'e' ancora modo di salvare la scheda. Se non si riesce a
  // leggerlo non si scrive niente; a meno che non sia gia' l'avvio a meta' di un
  // tentativo di prima: li' c'e' solo da guadagnare.
  std::vector<char> before(image.size());
  const bool haveBefore = readBack(fd, before);
  if(!haveBefore && !bootIsBroken)
  {
    close(fd);
    error = "cannot read the card";
    return false;
  }

  const auto put = [fd](const std::vector<char>& data) {
    if(lseek(fd, UBOOT_OFFSET, SEEK_SET) != UBOOT_OFFSET) return false;

    size_t done = 0;
    while(done < data.size())
    {
      const ssize_t n = write(fd, data.data() + done, data.size() - done);
      if(n <= 0) return false;
      done += static_cast<size_t>(n);
    }
    if(fsync(fd) != 0) return false;

    // Rilettura di conferma: se qui non combacia, meglio saperlo adesso
    // che al prossimo avvio davanti a uno schermo nero.
    std::vector<char> check(data.size());
    return readBack(fd, check) && check == data;
  };

  const bool ok = (haveBefore && before == image) || put(image);
  if(ok)
  {
    writtenDram = mhz;
    bootIsBroken = false;
  }
  else
  {
    // Rimettere quello che c'era non basta, se quello che c'era era gia'
    // l'avvio a meta' di un tentativo di prima
    if(!haveBefore || !put(before))
      bootIsBroken = true;
    error = bootIsBroken ? "card error, leave it on" : "card error";
  }

  close(fd);
  return ok;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool R77Hardware::bootBroken()
{
  return bootIsBroken;
}
