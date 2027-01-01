//============================================================================
//
//   Retron 77 - finestra "OC settings"
//
//   Aggiunta locale, non fa parte di Stella ufficiale.
//
//============================================================================

#include "OverclockDialog.hxx"

static constexpr const char* MAY_NOT_START = "The card may not start: press OK to fix it";

#include "OSystem.hxx"
#include "Settings.hxx"
#include "FrameBuffer.hxx"
#include "Font.hxx"
#include "PopUpWidget.hxx"
#include "Widget.hxx"
#include "MessageBox.hxx"
#include "Variant.hxx"

#include "R77Hardware.hxx"

#include <algorithm>

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OverclockDialog::OverclockDialog(OSystem& osystem, DialogContainer& parent,
                                 const GUI::Font& font, int max_w, int max_h)
  : Dialog(osystem, parent, font, "OC settings")
{
  const int lineHeight   = Dialog::lineHeight(),
            fontWidth    = Dialog::fontWidth(),
            buttonHeight = Dialog::buttonHeight(),
            VBORDER      = Dialog::vBorder(),
            HBORDER      = Dialog::hBorder(),
            VGAP         = Dialog::vGap();

  WidgetArray wid;
  VariantList items;

  // Righe di contenuto (CPU, CPU nei menu, GPU, DRAM + nota, pulsante B/W,
  // stato, temperatura, lettura dal vivo) piu' la riga dei pulsanti.
  // Aggiungendo voci va aggiornata anche questa, o i pulsanti in fondo
  // finiscono fuori dalla finestra.
  setSize(44 * fontWidth + HBORDER * 2,
          VBORDER * 2 + _th + 11 * (lineHeight + VGAP) + VGAP * 7 + buttonHeight,
          max_w, max_h);

  int xpos = HBORDER;
  int ypos = VBORDER + _th;

  const int pwidth = font.getStringWidth("1200 MHz (OC)  ");

  // --- CPU ---------------------------------------------------------------
  // Sono i passi veri della tabella del kernel: fra 1104 e 1200 non c'e'
  // niente, e sopra 1200 il driver taglia comunque. Sotto, 912 e' il gradino
  // a cui scende da sola la protezione termica a 75 gradi.
  VarList::push_back(items, "1200 MHz (OC)", R77Hardware::CPU_OC_KHZ);
  VarList::push_back(items, "1104 MHz", R77Hardware::CPU_MID_KHZ);
  VarList::push_back(items, "1008 MHz", R77Hardware::CPU_STD_KHZ);
  VarList::push_back(items, "912 MHz (UC)", R77Hardware::CPU_UC_KHZ);
  myCpuPopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                               items, "CPU        ", 0, kCpuChanged);
  wid.push_back(myCpuPopup);
  ypos += lineHeight + VGAP * 2;

  // --- CPU nei menu ------------------------------------------------------
  // Nel lanciatore e nei menu non c'e' niente da emulare: si scende e si
  // risale appena parte il gioco. La scelta qui sopra resta quella del gioco.
  items.clear();
  VarList::push_back(items, "480 MHz", R77Hardware::CPU_IDLE_KHZ);
  VarList::push_back(items, "600 MHz", 600000);
  VarList::push_back(items, "648 MHz", 648000);
  VarList::push_back(items, "same as game", R77Hardware::CPU_IDLE_OFF);
  myCpuIdlePopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                                   items, "in menus   ", 0, kCpuChanged);
  wid.push_back(myCpuIdlePopup);
  ypos += lineHeight + VGAP * 2;

  // --- GPU ---------------------------------------------------------------
  // The vendor DVFS table (gpu_dvfs_table in the board sys_config) has only
  // three steps - 312, 384 and 456 MHz - and holds all of them at 1.2 V: this
  // GPU has no voltage scaling at all. Anything above 456 is outside that
  // table at a fixed voltage, so 528 and 576 are marked (OC) like the DRAM
  // steps are.
  //
  // They are not made up numbers: both are exact entries of the GPU PLL table
  // (24 MHz x 22 and x 24), the boot configuration already prepares pll_gpu
  // for 576, and Allwinner rates the H3 Mali-400 MP2 at up to 600 MHz.
  //
  // This knob matters for speed, not only for heat: emulation does not touch
  // the GPU, but presentation does - every frame is scaled from 320x240 to
  // the output resolution - and with a downclocked CPU raising the GPU has
  // been measured to make games run better.
  items.clear();
  VarList::push_back(items, "576 MHz (OC)", 576);
  VarList::push_back(items, "528 MHz (OC)", 528);
  VarList::push_back(items, "456 MHz", 456);
  VarList::push_back(items, "384 MHz", 384);
  VarList::push_back(items, "312 MHz", 312);
  VarList::push_back(items, "252 MHz (std)", 252);
  VarList::push_back(items, "168 MHz (UC)", 168);
  myGpuPopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                               items, "GPU        ", 0, kGpuChanged);
  wid.push_back(myGpuPopup);
  ypos += lineHeight + VGAP * 2;

  // --- DRAM --------------------------------------------------------------
  // Il passo della PLL della DRAM e' di 24 MHz. Sopra 624 e' terreno
  // inesplorato: la tensione non si alza, e una DRAM instabile non rallenta,
  // corrompe. Si prova col memtester, non giocando.
  //
  // Solo i passi che si possono davvero scrivere: una scheda aggiornata col
  // solo uImage puo' non avere la cartella sys/uboot.
  items.clear();
  {
    const int inUse = R77Hardware::load().dramMHz;
    const auto add = [&items, inUse](string_view name, int mhz) {
      if(mhz == inUse || mhz == R77Hardware::DRAM_STD_MHZ ||
         !R77Hardware::dramBlobPath(mhz).empty())
        VarList::push_back(items, name, mhz);
    };
    add("720 MHz (OC)", 720);
    add("696 MHz (OC)", 696);
    add("672 MHz (OC)", 672);
    add("648 MHz (OC)", 648);
    add("624 MHz (std)", 624);
    add("504 MHz", 504);
    add("480 MHz", 480);
    add("408 MHz", 408);
  }
  myDramPopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                                items, "DRAM       ", 0, kDramChanged);
  wid.push_back(myDramPopup);
  ypos += lineHeight + VGAP;

  // Questa riga dice anche com'e' andata: quella di stato sotto si riscrive da
  // sola tre volte al secondo, e un esito li' sparirebbe subito.
  myDramNote = new StaticTextWidget(this, font, xpos, ypos + 1,
                                    "                                            ");
  ypos += lineHeight + VGAP * 3;

  // --- Cosa fa il pulsante posteriore COLOR / B-W ------------------------
  // Di serie fa il suo mestiere: parecchi giochi usano quell'interruttore per
  // funzioni vere. Chi preferisce averci la temperatura lo dice qui.
  items.clear();
  VarList::push_back(items, "colour switch", 0);
  VarList::push_back(items, "temperature", 1);
  myHotkeyPopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                                  items, "B/W button ", 0, kCpuChanged);
  wid.push_back(myHotkeyPopup);
  ypos += lineHeight + VGAP * 2;

  myStatus = new StaticTextWidget(this, font, xpos, ypos + 1,
                                  "                                          ");
  ypos += lineHeight + VGAP;

  // Seconda riga con la sola temperatura: nella riga "NOW" sta in fondo, in
  // mezzo ad altri numeri, e la si cerca ogni volta.
  myTemp = new StaticTextWidget(this, font, xpos, ypos + 1,
                                "                                          ");
  ypos += lineHeight + VGAP;

  // Lettura dal vivo di cosa mandano le porte: si aggiorna da sola, serve a
  // vedere se un pulsante arriva davvero.
  myRaw = new StaticTextWidget(this, font, xpos, ypos + 1,
                               "                                          ");
  ypos += lineHeight + VGAP;

  addDefaultsOKCancelBGroup(wid, font);
  addToFocusList(wid);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
OverclockDialog::~OverclockDialog()
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::loadConfig()
{
  const R77Hardware::Config config = R77Hardware::load();

  myCpuPopup->setSelected(std::to_string(config.cpuKHz),
                          std::to_string(R77Hardware::CPU_DEFAULT_KHZ));
  myCpuIdlePopup->setSelected(std::to_string(config.cpuIdleKHz),
                              std::to_string(R77Hardware::CPU_IDLE_KHZ));
  myGpuPopup->setSelected(std::to_string(config.gpuMHz),
                          std::to_string(R77Hardware::GPU_BOOT_MHZ));
  myDramPopup->setSelected(std::to_string(config.dramMHz),
                           std::to_string(R77Hardware::DRAM_STD_MHZ));
  myHotkeyPopup->setSelected(
      instance().settings().getBool("r77.temphotkey") ? "1" : "0", "0");
  // Senza la manopola nel kernel la voce c'e' ma non serve a niente:
  // meglio spegnerla che far credere di aver cambiato qualcosa.
  if(!R77Hardware::gpuControlAvailable())
    myGpuPopup->setEnabled(false);

  myShownDram = myDramPopup->getSelectedTag().toInt();
  myDramNote->setLabel(R77Hardware::bootBroken() ? MAY_NOT_START
                                                 : "DRAM changes after reboot");
  updateStatus();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::tick()
{
  // Circa tre volte al secondo: abbastanza per vedere un tasto premuto,
  // senza tempestare di letture il kernel.
  if(++myTickCount >= 20)
  {
    myTickCount = 0;

    const string raw = R77Hardware::rawInput();
    myRaw->setLabel(raw.empty() ? "ports: n/a" : raw);

    // La temperatura si muove mentre la finestra e' aperta: ferma direbbe
    // per sempre il valore di quando si e' aperta.
    updateStatus();
  }

  Dialog::tick();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::updateStatus()
{
  const int cpu  = R77Hardware::currentCpuKHz();
  const int gpu  = R77Hardware::currentGpuMHz();
  const int temp = R77Hardware::currentTempC();

  ostringstream buf;
  buf << "NOW: CPU ";
  if(cpu > 0) buf << (cpu / 1000) << " MHz"; else buf << "?";
  // Qui dentro siamo in un menu: se la frequenza da menu e' piu' bassa, la
  // riga direbbe un numero che non e' quello scelto per giocare. Si dice
  // perche', invece di far sembrare che la scelta non abbia funzionato.
  if(cpu > 0 && cpu != myCpuPopup->getSelectedTag().toInt()) buf << " (menu)";
  buf << "  GPU ";
  if(gpu > 0) buf << gpu << " MHz"; else buf << "n/a";
  if(temp > -1000) buf << "  " << temp << " C";

  myStatus->setLabel(buf.str());

  ostringstream tbuf;
  tbuf << "TEMP: ";
  if(temp > -1000) tbuf << temp << " C"; else tbuf << "n/a";
  myTemp->setLabel(tbuf.str());
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::saveConfig()
{
  save();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool OverclockDialog::save()
{
  // La DRAM resta quella del file finche' non e' riuscita la scrittura dello
  // SPL: se fallisse, il file mentirebbe sullo stato della scheda.
  R77Hardware::Config config = R77Hardware::load();
  config.cpuKHz     = myCpuPopup->getSelectedTag().toInt();
  config.cpuIdleKHz = myCpuIdlePopup->getSelectedTag().toInt();
  config.gpuMHz     = myGpuPopup->getSelectedTag().toInt();

  // Il secondo pulsante si azzera SEMPRE. Conservarlo com'era sulla scheda e'
  // stato un mio errore: quella riga, rimasta da una prova, spegneva le paddle
  // a ogni avvio senza che nel menu ci fosse piu' niente per accorgersene.
  config.secondButton = R77Hardware::SECOND_BUTTON_OFF;

  instance().settings().setValue("r77.temphotkey",
                                 myHotkeyPopup->getSelectedTag().toInt() != 0);

  const bool saved = R77Hardware::save(config);
  if(!saved)
    myDramNote->setLabel("NOT SAVED: is the card full?");

  // CPU e GPU: subito. Qui siamo dentro un menu, quindi si applica la
  // frequenza da menu: quella da gioco entra appena si torna a giocare.
  R77Hardware::applyClocksForPlaying(false);
  updateStatus();
  return saved;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::applyDramChoice()
{
  const int mhz = myDramPopup->getSelectedTag().toInt();
  StringList msg;
  msg.push_back("Set the DRAM to " + std::to_string(mhz) + " MHz on the card?");
  msg.push_back("It takes effect at the next power-on.");
  if(mhz > R77Hardware::DRAM_STD_MHZ)
  {
    msg.push_back("");
    msg.push_back("If the DRAM cannot stand it the console");
    msg.push_back("will not start, and the card has to be");
    msg.push_back("written again on a PC.");
  }

  myMessage = make_unique<GUI::MessageBox>(this, _font, msg, _w - 16, _h,
      kDramConfirm, kDramCancel, "Write", "Cancel", "DRAM", false);
  myMessage->show();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::setDefaults()
{
  myCpuPopup->setSelected(std::to_string(R77Hardware::CPU_DEFAULT_KHZ));
  myCpuIdlePopup->setSelected(std::to_string(R77Hardware::CPU_IDLE_KHZ));
  myGpuPopup->setSelected(std::to_string(R77Hardware::GPU_BOOT_MHZ));
  myDramPopup->setSelected(std::to_string(R77Hardware::DRAM_STD_MHZ));
  myHotkeyPopup->setSelected("0");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::handleCommand(CommandSender* sender, int cmd,
                                    int data, int id)
{
  switch(cmd)
  {
    case GuiObject::kOKCmd:
      // Se non si salva resta aperta, col motivo a video. Ma una scheda che non
      // parte viene prima: li' si scrive fuori dal filesystem, e puo' riuscire
      if(!save() && !R77Hardware::bootBroken())
        break;
      // solo se e' stata davvero cambiata, o se la scheda e' rimasta a meta'
      if(myDramPopup->getSelectedTag().toInt() != myShownDram || R77Hardware::bootBroken())
        applyDramChoice();
      else
        close();
      break;

    case GuiObject::kDefaultsCmd:
      setDefaults();
      break;

    case kDramConfirm:
    {
      const int mhz = myDramPopup->getSelectedTag().toInt();
      std::string error;
      if(R77Hardware::applyDram(mhz, error))
      {
        R77Hardware::Config config = R77Hardware::load();
        config.dramMHz = mhz;
        myShownDram = mhz;
        myDramNote->setLabel(R77Hardware::save(config)
            ? "DRAM written: turn the console off and on"
            : "DRAM written, but the settings are not");
      }
      else
      {
        myDramPopup->setSelected(std::to_string(myShownDram));
        myDramNote->setLabel("DRAM not written: " + error);
      }
      break;
    }

    case kDramCancel:
      // Annullata vuol dire annullata: la voce torna quella di prima, e il
      // prossimo OK non la ripropone
      myDramPopup->setSelected(std::to_string(myShownDram));
      myDramNote->setLabel(R77Hardware::bootBroken() ? MAY_NOT_START
                                                     : "DRAM not changed");
      break;

    default:
      Dialog::handleCommand(sender, cmd, data, id);
      break;
  }
}
