//============================================================================
//
//   Retron 77 - finestra "OC settings"
//
//   Aggiunta locale, non fa parte di Stella ufficiale.
//
//============================================================================

#include "OverclockDialog.hxx"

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
  items.clear();
  VarList::push_back(items, "720 MHz (OC)", 720);
  VarList::push_back(items, "696 MHz (OC)", 696);
  VarList::push_back(items, "672 MHz (OC)", 672);
  VarList::push_back(items, "648 MHz (OC)", 648);
  VarList::push_back(items, "624 MHz (std)", 624);
  VarList::push_back(items, "504 MHz", 504);
  VarList::push_back(items, "480 MHz", 480);
  VarList::push_back(items, "408 MHz", 408);
  myDramPopup = new PopUpWidget(this, font, xpos, ypos, pwidth, lineHeight,
                                items, "DRAM       ", 0, kDramChanged);
  wid.push_back(myDramPopup);
  ypos += lineHeight + VGAP;

  myDramNote = new StaticTextWidget(this, font, xpos, ypos + 1,
                                    "DRAM changes after reboot");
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
                          std::to_string(R77Hardware::CPU_OC_KHZ));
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

  myPendingDram = 0;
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
  R77Hardware::Config config;
  config.cpuKHz     = myCpuPopup->getSelectedTag().toInt();
  config.cpuIdleKHz = myCpuIdlePopup->getSelectedTag().toInt();
  config.gpuMHz     = myGpuPopup->getSelectedTag().toInt();
  config.dramMHz    = myDramPopup->getSelectedTag().toInt();

  instance().settings().setValue("r77.temphotkey",
                                 myHotkeyPopup->getSelectedTag().toInt() != 0);

  // CPU e GPU: subito. Qui siamo dentro un menu, quindi si applica la
  // frequenza da menu: quella da gioco entra appena si torna a giocare.
  R77Hardware::applyCpu(config.cpuIdleKHz == R77Hardware::CPU_IDLE_OFF
                        ? config.cpuKHz
                        : std::min(config.cpuIdleKHz, config.cpuKHz));
  if(R77Hardware::gpuControlAvailable())
    R77Hardware::applyGpu(config.gpuMHz);

  // DRAM: solo se e' stata davvero cambiata, e con conferma.
  const R77Hardware::Config previous = R77Hardware::load();

  // Il secondo pulsante si azzera SEMPRE. Conservarlo com'era sulla scheda e'
  // stato un mio errore: quella riga, rimasta da una prova, spegneva le paddle
  // a ogni avvio senza che nel menu ci fosse piu' niente per accorgersene.
  config.secondButton = R77Hardware::SECOND_BUTTON_OFF;

  if(config.dramMHz != previous.dramMHz)
    myPendingDram = config.dramMHz;

  // La DRAM viene scritta nel file solo quando la scrittura dello SPL e'
  // riuscita: se fallisse, il file mentirebbe sullo stato della scheda.
  config.dramMHz = previous.dramMHz;
  R77Hardware::save(config);

  updateStatus();

  if(myPendingDram != 0)
    applyDramChoice();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::applyDramChoice()
{
  StringList msg;
  msg.push_back("Changing the DRAM clock rewrites U-Boot");
  msg.push_back("on the microSD. It takes effect on reboot.");
  msg.push_back("");
  msg.push_back("Proceed?");

  myMessage = make_unique<GUI::MessageBox>(this, _font, msg, _w - 16, _h,
      kDramConfirm, "Write", "Cancel", "DRAM", false);
  myMessage->show();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void OverclockDialog::setDefaults()
{
  myCpuPopup->setSelected(std::to_string(R77Hardware::CPU_OC_KHZ));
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
      saveConfig();
      if(myPendingDram == 0)
        close();
      break;

    case GuiObject::kDefaultsCmd:
      setDefaults();
      break;

    case kDramConfirm:
    {
      std::string error;
      if(R77Hardware::applyDram(myPendingDram, error))
      {
        R77Hardware::Config config = R77Hardware::load();
        config.cpuKHz     = myCpuPopup->getSelectedTag().toInt();
        config.cpuIdleKHz = myCpuIdlePopup->getSelectedTag().toInt();
        config.gpuMHz     = myGpuPopup->getSelectedTag().toInt();
        config.dramMHz    = myPendingDram;
        R77Hardware::save(config);

        myStatus->setLabel("DRAM written: power off and on");
      }
      else
      {
        myStatus->setLabel("DRAM not written: " + error);
        myDramPopup->setSelected(std::to_string(R77Hardware::load().dramMHz));
      }

      myPendingDram = 0;
      break;
    }

    default:
      Dialog::handleCommand(sender, cmd, data, id);
      break;
  }
}
