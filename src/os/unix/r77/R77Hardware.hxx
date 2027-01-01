//============================================================================
//
//   Retron 77 - controllo delle frequenze (CPU, GPU, DRAM)
//
//   Aggiunta locale, non fa parte di Stella ufficiale.
//
//============================================================================

#ifndef R77_HARDWARE_HXX
#define R77_HARDWARE_HXX

#include <string>

/**
  Le tre frequenze della console, e i mezzi per cambiarle.

  CPU e GPU si cambiano a caldo scrivendo su sysfs, e l'effetto e' immediato.
  La DRAM no: la fissa lo SPL di U-Boot prima che Linux esista, quindi
  cambiarla vuol dire riscrivere lo SPL sulla scheda e riavviare.

  Le scelte finiscono in /mnt/sys/settings, che e' il file che rcS legge
  all'avvio: cosi' valgono anche al riavvio, e restano modificabili a mano.
*/
namespace R77Hardware {

  // CPU in kHz: sono i passi ammessi dallo script.bin di questa console.
  // Oltre i 1200 MHz non si va: il driver taglia a max_freq.
  static constexpr int CPU_OC_KHZ   = 1200000;  // "OC acceso"
  static constexpr int CPU_STD_KHZ  = 1008000;  // "OC spento"
  static constexpr int CPU_MID_KHZ  = 1104000;  // passo intermedio vero
  // Gradino vero della tabella del kernel, ed e' anche il livello a cui scende
  // da sola la protezione termica a 75 gradi. Il pavimento dichiarato dallo
  // script.bin e' 480000, quindi ci sta dentro.
  static constexpr int CPU_UC_KHZ   =  912000;
  // Frequenza tenuta nei menu e nel lanciatore, dove non c'e' niente da
  // emulare. 480000 e' il pavimento dichiarato dallo script.bin: sotto il
  // kernel non scende. Zero vuol dire "stessa del gioco", cioe' spento.
  static constexpr int CPU_IDLE_KHZ =  480000;
  // Quella di fabbrica: con il file assente, rovinato o senza la riga, e per
  // il pulsante "Defaults". Non 1200: su questa console si pianta.
  static constexpr int CPU_DEFAULT_KHZ = CPU_MID_KHZ;
  static constexpr int CPU_IDLE_OFF =       0;

  static constexpr int GPU_BOOT_MHZ = 252;     // come parte il driver
  static constexpr int GPU_IDLE_MHZ = 168;     // gradino piu' basso del menu
  static constexpr int GPU_MAX_MHZ  = 576;     // e il piu' alto
  static constexpr int DRAM_STD_MHZ = 624;     // quella dell'immagine liscia

  // Secondo pulsante di fuoco: le linee potenziometro della porta lette come
  // contatto invece che come paddle. 0 spento, 1 porta 1, 2 porta 2, 3 tutte
  // e due. Da spento le paddle funzionano come sempre.
  static constexpr int SECOND_BUTTON_OFF = 0;

  struct Config
  {
    int cpuKHz{CPU_DEFAULT_KHZ};
    int cpuIdleKHz{CPU_IDLE_KHZ};
    int gpuMHz{GPU_BOOT_MHZ};
    int dramMHz{DRAM_STD_MHZ};
    int secondButton{SECOND_BUTTON_OFF};
  };

  /** Legge le scelte da /mnt/sys/settings; i valori assenti restano ai
      predefiniti. Tiene conto anche del vecchio DONT_OVERCLOCK. */
  Config load();

  /** Riscrive /mnt/sys/settings conservando tutte le altre righe. Falso se
      la scheda e' piena o non si puo' scrivere: allora resta il file di prima. */
  bool save(const Config& config);

  /** Quanti fotogrammi far girare al banco di prova (riga "BENCH="), 0 se
      la riga non c'e'. Sta fuori da Config apposta: save() non la scrive, e
      cosi' confermare qualcosa nel menu OC non puo' cancellarla. */
  int benchFrames();

  /** Frequenza CPU realmente in uso adesso (kHz), 0 se non leggibile. */
  int currentCpuKHz();


  /** Frequenza GPU realmente in uso adesso (MHz), 0 se non leggibile. */
  int currentGpuMHz();

  /** Temperatura del SoC in gradi centigradi, -1000 se non leggibile.
      E' la piu' alta fra i canali del sensore. Costa una lettura che il
      kernel annota nel proprio log: si chiama quando serve, non di continuo. */
  int currentTempC();

  /** Applica subito, senza riavvio. */
  bool applyCpu(int kHz);

  /** Mette la frequenza da gioco o quella da menu, secondo cosa c'e' scritto
      nelle impostazioni. Chiamata a ogni cambio di stato dell'emulatore, per
      questo tiene in caldo le impostazioni invece di rileggere il file ogni
      volta; save() rimette a zero quella copia. Prima del primo gioco non
      supera le frequenze dell'accensione. */
  void applyClocksForPlaying(bool playing);
  bool applyGpu(int mhz);
  bool applySecondButton(int mode);

  /** Vero se il kernel espone la manopola della GPU. */
  bool gpuControlAvailable();

  /** Vero se il kernel espone la manopola del secondo pulsante. */
  bool secondButtonAvailable();

  /** Quello che il microcontrollore sta mandando adesso dalle due porte,
      cosi' com'e'. Stringa vuota se il kernel non lo espone. Serve a vedere
      dal vivo se un pulsante arriva o no. */
  std::string rawInput();

  /** Scrive sulla microSD lo SPL con il clock DRAM richiesto e lo rilegge
      per conferma. Prima controlla che il file sia intero: con un avvio
      rovinato la console non parte piu'. Ha effetto al prossimo avvio. In
      caso di errore torna false e riempie 'error' con il motivo (corto: va
      in una riga della finestra). */
  bool applyDram(int mhz, std::string& error);

  // Una scrittura della DRAM si e' fermata a meta' e non si e' potuto rimettere
  // l'avvio di prima: la scheda puo' non partire, finche' non se ne scrive uno
  // buono.
  bool bootBroken();

  /** Percorso del blob per un dato clock, vuoto se non c'e' sulla scheda. */
  std::string dramBlobPath(int mhz);

} // namespace R77Hardware

#endif
