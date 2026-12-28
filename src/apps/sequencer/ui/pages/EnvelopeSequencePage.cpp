#include "EnvelopeSequencePage.h"

#include "Pages.h"

#include "ui/LedPainter.h"
#include "ui/painters/WindowPainter.h"

#include "core/utils/StringBuilder.h"

enum class ContextAction {
    Init,
    Duplicate,
    Last
};

static const ContextMenuModel::Item contextMenuItems[] = {
    { "INIT" },
    { "DUPL" },
};

EnvelopeSequencePage::EnvelopeSequencePage(PageManager &manager, PageContext &context) :
    ListPage(manager, context, _listModel)
{}

void EnvelopeSequencePage::enter() {
    _listModel.setTrack(_project.selectedTrack().envelopeTrack());
    _listModel.setProject(_project);
}

void EnvelopeSequencePage::exit() {
}

void EnvelopeSequencePage::draw(Canvas &canvas) {
    WindowPainter::clear(canvas);
    WindowPainter::drawHeader(canvas, _model, _engine, "SEQUENCE");
    WindowPainter::drawActiveFunction(canvas, Track::trackModeName(_project.selectedTrack().trackMode()));
    WindowPainter::drawFooter(canvas);

    ListPage::draw(canvas);
}

void EnvelopeSequencePage::updateLeds(Leds &leds) {
    ListPage::updateLeds(leds);
}

void EnvelopeSequencePage::keyPress(KeyPressEvent &event) {
    const auto &key = event.key();

    if (key.isContextMenu()) {
        contextShow();
        event.consume();
        return;
    }

    if (key.pageModifier()) {
        return;
    }

    if (!event.consumed()) {
        ListPage::keyPress(event);
    }
}

void EnvelopeSequencePage::contextShow() {
    showContextMenu(ContextMenu(
        contextMenuItems,
        int(ContextAction::Last),
        [&] (int index) { contextAction(index); },
        [&] (int index) { return contextActionEnabled(index); }
    ));
}

void EnvelopeSequencePage::contextAction(int index) {
    switch (ContextAction(index)) {
    case ContextAction::Init:
        initSequence();
        break;
    case ContextAction::Duplicate:
        duplicateSequence();
        break;
    case ContextAction::Last:
        break;
    }
}

bool EnvelopeSequencePage::contextActionEnabled(int index) const {
    return true;
}

void EnvelopeSequencePage::initSequence() {
    _listModel.sequence().clear();
    showMessage("SEQUENCE INITIALIZED");
}

void EnvelopeSequencePage::duplicateSequence() {
    if (_project.selectedTrack().duplicatePattern(_project.selectedPatternIndex())) {
        showMessage("SEQUENCE DUPLICATED");
    }
}
