//============================================================================
//
//   Retron 77 - finestra "OC settings"
//
//   Aggiunta locale, non fa parte di Stella ufficiale.
//
//============================================================================

#ifndef OVERCLOCK_DIALOG_HXX
#define OVERCLOCK_DIALOG_HXX

class CommandSender;
class DialogContainer;
class OSystem;
class PopUpWidget;
class StaticTextWidget;

namespace GUI { class MessageBox; }

#include "Dialog.hxx"
#include "bspf.hxx"

/**
  Le tre frequenze della console in una finestra sola.

  CPU e GPU cambiano appena si preme OK. La DRAM no: si riscrive lo SPL
  sulla microSD e serve un riavvio, quindi viene chiesta conferma.
*/
class OverclockDialog : public Dialog
{
  public:
    OverclockDialog(OSystem& osystem, DialogContainer& parent,
                    const GUI::Font& font, int max_w, int max_h);
    ~OverclockDialog() override;

  private:
    void loadConfig() override;
    void saveConfig() override;
    void setDefaults() override;
    void handleCommand(CommandSender* sender, int cmd, int data, int id) override;

    void tick() override;
    void updateStatus();
    void applyDramChoice();
    bool save();

    PopUpWidget* myCpuPopup{nullptr};
    PopUpWidget* myCpuIdlePopup{nullptr};
    PopUpWidget* myGpuPopup{nullptr};
    PopUpWidget* myDramPopup{nullptr};
    PopUpWidget* myHotkeyPopup{nullptr};

    StaticTextWidget* myStatus{nullptr};
    StaticTextWidget* myTemp{nullptr};
    StaticTextWidget* myDramNote{nullptr};
    StaticTextWidget* myRaw{nullptr};

    unique_ptr<GUI::MessageBox> myMessage;

    // La DRAM che la finestra mostrava aprendosi: si scrive solo se cambia
    int myShownDram{0};
    int myTickCount{0};

    enum {
      kCpuChanged  = 'OCcp',
      kGpuChanged  = 'OCgp',
      kDramChanged = 'OCdr',
      kDramConfirm = 'OCdc',
      kDramCancel  = 'OCdx'
    };

    // Following constructors and assignment operators not supported
    OverclockDialog() = delete;
    OverclockDialog(const OverclockDialog&) = delete;
    OverclockDialog(OverclockDialog&&) = delete;
    OverclockDialog& operator=(const OverclockDialog&) = delete;
    OverclockDialog& operator=(OverclockDialog&&) = delete;
};

#endif
