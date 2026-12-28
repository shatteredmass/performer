#pragma once

#include "ListPage.h"

#include "ui/model/EnvelopeSequenceListModel.h"

// Envelope SEQ page: every per-pattern setting of an Envelope Track as a list (SPEC.md 6).
class EnvelopeSequencePage : public ListPage {
public:
    EnvelopeSequencePage(PageManager &manager, PageContext &context);

    virtual void enter() override;
    virtual void exit() override;

    virtual void draw(Canvas &canvas) override;
    virtual void updateLeds(Leds &leds) override;

    virtual void keyPress(KeyPressEvent &event) override;

private:
    void contextShow();
    void contextAction(int index);
    bool contextActionEnabled(int index) const;

    void initSequence();
    void duplicateSequence();

    EnvelopeSequenceListModel _listModel;
};
