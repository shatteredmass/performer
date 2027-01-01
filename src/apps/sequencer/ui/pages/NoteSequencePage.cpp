#include "NoteSequencePage.h"

#include "Pages.h"

#include "ui/LedPainter.h"
#include "ui/painters/WindowPainter.h"
#include "ui/painters/ZoneBandPainter.h"

#include "core/utils/StringBuilder.h"

enum class ContextAction {
    Init,
    Copy,
    Paste,
    Duplicate,
    Route,
    Last
};

static const ContextMenuModel::Item contextMenuItems[] = {
    { "INIT" },
    { "COPY" },
    { "PASTE" },
    { "DUPL" },
    { "ROUTE" },
};


NoteSequencePage::NoteSequencePage(PageManager &manager, PageContext &context) :
    ListPage(manager, context, _listModel)
{}

void NoteSequencePage::enter() {
    _listModel.setSequence(&_project.selectedNoteSequence());
    _listModel.setProject(&_project);
}

void NoteSequencePage::exit() {
    _listModel.setSequence(nullptr);
}

void NoteSequencePage::draw(Canvas &canvas) {
    WindowPainter::clear(canvas);
    WindowPainter::drawHeader(canvas, _model, _engine, "SEQUENCE");
    WindowPainter::drawActiveFunction(canvas, Track::trackModeName(_project.selectedTrack().trackMode()));
    WindowPainter::drawFooter(canvas);

    // Tonnetz rows come and go with the mode
    if (selectedRow() >= _listModel.rows()) {
        setSelectedRow(_listModel.rows() - 1);
    }

    ListPage::draw(canvas);

    drawZoneBand(canvas);
}

// The CV Level zone band lives at the right edge while Move = CV and CV Read = Level - exactly when
// the Buffer and Split rows are shown. Drawn after the list cells so it sits over the dead space
// right of the value column, never touching the menu rows.
void NoteSequencePage::drawZoneBand(Canvas &canvas) {
    const auto &sequence = _project.selectedNoteSequence();
    if (!sequence.isTonnetz()) {
        return;
    }
    auto source = sequence.tonnetzMoveSource();
    if (source == NoteSequence::TonnetzMoveSource::Steps || source == NoteSequence::TonnetzMoveSource::Random) {
        return;
    }
    if (sequence.tonnetzCvRead() != NoteSequence::TonnetzCvRead::Level) {
        return;
    }

    // highlight the boundary whose row is being edited
    ZoneBandPainter::Edit editMark = ZoneBandPainter::Edit::None;
    if (edit()) {
        switch (_listModel.itemForRow(selectedRow())) {
        case NoteSequenceListModel::TonnetzBuffer: editMark = ZoneBandPainter::Edit::Buffer; break;
        case NoteSequenceListModel::TonnetzSplit:  editMark = ZoneBandPainter::Edit::Split; break;
        default: break;
        }
    }

    ZoneBandPainter::draw(canvas, sequence.tonnetzBufferVolts(), sequence.tonnetzSplitVolts(), editMark);
}

void NoteSequencePage::updateLeds(Leds &leds) {
    ListPage::updateLeds(leds);
}

void NoteSequencePage::keyPress(KeyPressEvent &event) {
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

void NoteSequencePage::contextShow() {
    showContextMenu(ContextMenu(
        contextMenuItems,
        int(ContextAction::Last),
        [&] (int index) { contextAction(index); },
        [&] (int index) { return contextActionEnabled(index); }
    ));
}

void NoteSequencePage::contextAction(int index) {
    switch (ContextAction(index)) {
    case ContextAction::Init:
        initSequence();
        break;
    case ContextAction::Copy:
        copySequence();
        break;
    case ContextAction::Paste:
        pasteSequence();
        break;
    case ContextAction::Duplicate:
        duplicateSequence();
        break;
    case ContextAction::Route:
        initRoute();
        break;
    case ContextAction::Last:
        break;
    }
}

bool NoteSequencePage::contextActionEnabled(int index) const {
    switch (ContextAction(index)) {
    case ContextAction::Paste:
        return _model.clipBoard().canPasteNoteSequence();
    case ContextAction::Route:
        return _listModel.routingTarget(selectedRow()) != Routing::Target::None;
    default:
        return true;
    }
}

void NoteSequencePage::initSequence() {
    _project.selectedNoteSequence().clear();
    showMessage("SEQUENCE INITIALIZED");
}

void NoteSequencePage::copySequence() {
    _model.clipBoard().copyNoteSequence(_project.selectedNoteSequence());
    showMessage("SEQUENCE COPIED");
}

void NoteSequencePage::pasteSequence() {
    _model.clipBoard().pasteNoteSequence(_project.selectedNoteSequence());
    showMessage("SEQUENCE PASTED");
}

void NoteSequencePage::duplicateSequence() {
    if (_project.selectedTrack().duplicatePattern(_project.selectedPatternIndex())) {
        showMessage("SEQUENCE DUPLICATED");
    }
}

void NoteSequencePage::initRoute() {
    _manager.pages().top.editRoute(_listModel.routingTarget(selectedRow()), _project.selectedTrackIndex());
}
