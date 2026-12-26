// The LVCE desktop application: a code editor with transport controls. Saving (or Ctrl+Return)
// while a song plays re-renders it and swaps the new audio in at the same musical time.
#include <cstdio>
#include <memory>
#include <optional>
#include <thread>

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QLineEdit>
#include <QInputDialog>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QSaveFile>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleHints>
#include <QTextBlock>
#include <QTimer>
#include <QCloseEvent>

#include <lvce/app/edit.hpp>
#include <lvce/app/ustx.hpp>
#include <lvce/core/time.hpp>
#include <lvce/lang/compile.hpp>
#include <lvce/app/session.hpp>
#include <lvce/audio/device.hpp>
#include <lvce/audio/live.hpp>

#include "editor.hpp"
#include "highlighter.hpp"
#include "piano_roll.hpp"
#include "theme.hpp"

namespace {

std::filesystem::path to_path(const QString& s) { return std::filesystem::path(s.toStdU16String()); }

const char* const kExample =
    "tempo 100;\n"
    "track vocal {\n"
    "  part verse {\n"
    "    note C4 1/4 \"さ\"; note D4 1/4 \"く\"; note E4 1/4 \"ら\"; rest 1/4;\n"
    "    note C4 1/2 \"か\"; @vibrato note G4 1/2 \"ー\";\n"
    "  }\n"
    "}\n";

class MainWindow : public QMainWindow {
 public:
  MainWindow() {
    editor_ = new lvce::gui::Editor;
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSize(font.pointSize() + 1);
    default_text_size_ = font.pointSize();
    editor_->setFont(font);
    editor_->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor_->set_text_size(QSettings().value("text_size", default_text_size_).toInt());
    editor_->on_text_size_changed = [this] { QSettings().setValue("text_size", editor_->text_size()); };
    new lvce::gui::Highlighter(editor_->document());
    messages_ = new QListWidget;
    auto* split = new QSplitter(Qt::Vertical);
    roll_ = new lvce::gui::PianoRoll;
    roll_->on_note_clicked = [this](int line, int column) { jump(line, column); };
    roll_->on_note_dragged = [this](const lvce::app::OutlineNote& note, int midi, std::int64_t ticks) { drag_note(note, midi, ticks); };
    roll_->on_note_double_clicked = [this](const lvce::app::OutlineNote& note) { change_lyric(note); };
    roll_->on_note_menu = [this](const lvce::app::OutlineNote& note, QPoint at) { note_menu(note, at); };
    roll_->on_space_menu = [this](const lvce::app::OutlineNote& before, std::int64_t gap, int midi, QPoint at) {
      QMenu menu(this);
      menu.addAction("&Add note here", this, [&] { add_note(before, gap, midi); });
      menu.exec(at);
    };
    roll_->on_seek = [this](double seconds) { seek(seconds); };
    split->addWidget(editor_);
    split->addWidget(roll_);
    split->addWidget(messages_);
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 3);
    split->setStretchFactor(2, 1);
    split->setSizes({360, 220, 90});
    messages_->hide();  // shown when there is something to say
    setCentralWidget(split);
    time_ = new QLabel;
    statusBar()->addPermanentWidget(time_);

    auto* file = menuBar()->addMenu("&File");
    auto* song = menuBar()->addMenu("&Song");
    auto* view = menuBar()->addMenu("&View");
    auto* shown = view->addMenu("Piano roll &tracks");
    shown->addAction("&All tracks");  // replaced when the menu opens
    build_track_menu(shown);
    auto* settings = menuBar()->addMenu("S&ettings");
    const auto add = [this](QMenu* menu, const QString& text, const QKeySequence& keys, auto slot) {
      auto* a = menu->addAction(text);
      a->setShortcut(keys);
      connect(a, &QAction::triggered, this, slot);
      return a;
    };
    add(file, "&Open…", QKeySequence::Open, [this] { open_dialog(); });
    add(file, "&Save", QKeySequence::Save, [this] { if (save() && playing_) apply(); });
    add(file, "Save &As…", QKeySequence::SaveAs, [this] { save_as(); });
    add(file, "&Export WAV…", Qt::CTRL | Qt::Key_E, [this] { export_dialog(); });
    add(file, "Export to Open&Utau (.ustx)…", {}, [this] { export_ustx(); });
    add(file, "&Quit", QKeySequence::Quit, [this] { close(); });
    add(song, "&Play", Qt::Key_F5, [this] { play(); });
    add(song, "S&top", Qt::Key_F6, [this] { stop(); });
    add(song, "&Apply changes", Qt::CTRL | Qt::Key_Return, [this] { apply(); });
    auto_apply_ = song->addAction("Apply a&utomatically");
    auto_apply_->setCheckable(true);
    auto_apply_->setChecked(QSettings().value("auto_apply", false).toBool());
    connect(auto_apply_, &QAction::toggled, this, [](bool on) { QSettings().setValue("auto_apply", on); });
    loop_ = song->addAction("&Loop");
    loop_->setCheckable(true);
    connect(loop_, &QAction::toggled, this, [this](bool on) {
      if (current_) player_.set_loop(0, on ? current_->frames() : 0);
    });
    loop_->setShortcut(Qt::CTRL | Qt::Key_L);
    add(view, "Zoom &in", {}, [this] { editor_->zoom(1); })
        ->setShortcuts({QKeySequence::ZoomIn, QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    add(view, "Zoom &out", QKeySequence::ZoomOut, [this] { editor_->zoom(-1); });
    add(view, "&Normal size", Qt::CTRL | Qt::Key_0, [this] { editor_->set_text_size(default_text_size_); });
    add(settings, "Choose &voicebank folder…", {}, [this] { choose("bank", true, "Voicebank folder"); });
    add(settings, "Choose &resampler…", {}, [this] { choose("resampler", false, "Resampler program"); });
    add(settings, "Use the built-in &tone instead", {}, [this] { set_setting("resampler", {}); });
    add(settings, "Choose folder for temporary &files…", {}, [this] { choose("work", true, "Folder for renders"); });

    // A click shows the place but leaves the keyboard here, so that Ctrl+C copies the message;
    // Ctrl or Shift extend the selection. Double-click or Enter goes on to the editor.
    connect(messages_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { jump(item, true); });
    connect(messages_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
      if (!(QApplication::keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier))) jump(item, false);
    });
    messages_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    messages_->setContextMenuPolicy(Qt::ActionsContextMenu);
    auto* copy = new QAction("&Copy", messages_);
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    connect(copy, &QAction::triggered, this, [this] { copy_messages(false); });
    auto* copy_all = new QAction("Copy &all", messages_);
    connect(copy_all, &QAction::triggered, this, [this] { copy_messages(true); });
    messages_->addActions({copy, copy_all});
    connect(editor_->document(), &QTextDocument::modificationChanged, this, &QWidget::setWindowModified);
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] { update_time(); });
    tick->start(30);

    // The piano roll follows typing; while a song plays it shows what is playing instead.
    auto* typed = new QTimer(this);
    typed->setSingleShot(true);
    typed->setInterval(400);
    connect(editor_, &QPlainTextEdit::textChanged, typed, [typed] { typed->start(); });
    connect(typed, &QTimer::timeout, this, [this] { preview(); });

    editor_->setPlainText(QString::fromUtf8(kExample));
    editor_->document()->setModified(false);
    set_path({});
    resize(900, 640);
  }

  ~MainWindow() override {
    worker_ = {};  // requests a stop and joins before anything it uses goes away
    if (device_) {
      device_->stop();
      device_->close();
    }
  }

  bool load(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
      report("cannot open " + path + ": " + f.errorString());
      return false;
    }
    editor_->setPlainText(QString::fromUtf8(f.readAll()));
    editor_->document()->setModified(false);
    set_path(path);
    start_at_ = 0;
    if (!smoke_) QSettings().setValue("last_file", path);
    preview();
    return true;
  }

  void load_last() {
    const QString path = QSettings().value("last_file").toString();
    if (!path.isEmpty() && QFile::exists(path)) load(path);
  }

  // Test support: save a picture of the window once the smoke build is done.
  QString picture;

  // Test support: render without a sound card and report through the exit code.
  void smoke(const QString& folder) {
    smoke_ = true;
    settings_override_bank_ = folder + "/bank";
    load(folder + "/song.lvce");
    apply();
  }

 protected:
  void closeEvent(QCloseEvent* event) override {
    if (may_discard()) event->accept();
    else event->ignore();
  }

 private:
  // ---- files ------------------------------------------------------------------------------
  void set_path(const QString& path) {
    path_ = path;
    setWindowTitle((path.isEmpty() ? QString("untitled") : QDir::toNativeSeparators(path)) + "[*] - LVCE");
  }
  bool may_discard() {
    if (smoke_ || !editor_->document()->isModified()) return true;
    const auto answer = QMessageBox::question(this, "LVCE", "Save your changes?",
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) return save();
    return answer == QMessageBox::Discard;
  }
  void open_dialog() {
    if (!may_discard()) return;
    const auto path = QFileDialog::getOpenFileName(this, "Open song", path_, "LVCE songs (*.lvce);;All files (*)");
    if (!path.isEmpty()) load(path);
  }
  bool save_as() {
    const auto path = QFileDialog::getSaveFileName(this, "Save song", path_, "LVCE songs (*.lvce)");
    if (path.isEmpty()) return false;
    set_path(path);
    return save();
  }
  bool save() {
    if (path_.isEmpty()) return save_as();
    QSaveFile f(path_);
    const QByteArray text = editor_->toPlainText().toUtf8();
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
      report("cannot save " + path_ + ": " + f.errorString());
      return false;
    }
    editor_->document()->setModified(false);
    QSettings().setValue("last_file", path_);
    return true;
  }
  void export_dialog() {
    const QString suggested = path_.isEmpty() ? QString("song.wav") : QFileInfo(path_).path() + "/" + QFileInfo(path_).completeBaseName() + ".wav";
    const auto path = QFileDialog::getSaveFileName(this, "Export WAV", suggested, "WAV audio (*.wav)");
    if (path.isEmpty()) return;
    export_to_ = path;
    apply();  // export what is in the editor now; unchanged notes come from the cache
  }
  void write_export(const lvce::app::Build& build) {
    const QString path = std::exchange(export_to_, {});
    if (!build.clip || !build.complete) {
      report_more("not exported: the song could not be rendered completely");
      return;
    }
    const auto written = lvce::app::export_wav(*build.clip, to_path(path));
    if (written) statusBar()->showMessage("Exported " + QDir::toNativeSeparators(path), 8000);
    else report_more("cannot export: " + QString::fromStdString(written.error()));
  }
  void report_more(const QString& text) {
    messages_->addItem(text);
    messages_->show();
  }

  // A drag in the piano roll becomes an edit of the code, one step of undo.
  void drag_note(const lvce::app::OutlineNote& note, int midi, std::int64_t ticks) {
    change_code([&](std::string_view source) {
      return lvce::app::edit_note(source, {note.line, note.column, note.midi, note.ticks, midi, ticks});
    });
  }
  void note_action(const lvce::app::OutlineNote& note, lvce::app::NoteAction action, const std::string& lyric = {}) {
    change_code([&](std::string_view source) {
      return lvce::app::act_on_note(source, {note.line, note.column, note.midi, note.ticks, note.midi, note.ticks}, action, lyric);
    });
  }
  void change_lyric(const lvce::app::OutlineNote& note) {
    bool accepted = false;
    const QString lyric = QInputDialog::getText(this, "Lyric", "Lyric of this note:", QLineEdit::Normal,
                                                QString::fromStdString(note.lyric), &accepted);
    if (accepted && lyric.toStdString() != note.lyric) note_action(note, lvce::app::NoteAction::Lyric, lyric.toStdString());
  }
  void note_menu(const lvce::app::OutlineNote& note, QPoint at) {
    using A = lvce::app::NoteAction;
    QMenu menu(this);
    menu.addAction("Change &lyric…", this, [this, note] { change_lyric(note); });
    menu.addAction("&Add a note after", this, [this, note] { add_note(note, 0, note.midi); });
    menu.addAction("&Split in two", this, [this, note] { note_action(note, A::Split); });
    menu.addAction("Delete, &keep the gap", this, [this, note] { note_action(note, A::Rest); });
    menu.addAction("&Delete and close the gap", this, [this, note] { note_action(note, A::Remove); });
    menu.exec(at);
  }
  // A quarter note with the lyric of the note before it.
  void add_note(const lvce::app::OutlineNote& before, std::int64_t gap, int midi) {
    change_code([&](std::string_view source) {
      return lvce::app::add_note(source, {before.line, before.column, before.midi, before.ticks, before.midi, before.ticks}, gap,
                                 lvce::core::kTicksPerQuarter, midi, before.lyric.empty() ? std::string_view("a") : before.lyric);
    });
  }
  // Makes the replacements `make` returns for the current text, as one step of undo.
  template <typename Make>
  void change_code(const Make& make) {
    const QByteArray source = editor_->toPlainText().toUtf8();
    const auto made = make(std::string_view{source.constData(), static_cast<std::size_t>(source.size())});
    if (!made) {
      statusBar()->showMessage(QString::fromStdString(made.error()), 8000);
      return;
    }
    QTextCursor cursor(editor_->document());
    cursor.beginEditBlock();
    for (const auto& r : *made) {  // last first, so earlier offsets still hold
      const auto from = QString::fromUtf8(source.left(static_cast<qsizetype>(r.offset))).size();
      const auto to = QString::fromUtf8(source.left(static_cast<qsizetype>(r.offset + r.length))).size();
      cursor.setPosition(static_cast<int>(from));
      cursor.setPosition(static_cast<int>(to), QTextCursor::KeepAnchor);
      cursor.insertText(QString::fromStdString(r.text));
    }
    cursor.endEditBlock();
    redraw_roll();
    if (playing_) apply();
  }
  // Shows the code as it is now, without waiting for it to be rendered.
  void redraw_roll() {
    lvce::app::Outline outline;
    if (lvce::app::outline_of_source(editor_->toPlainText().toStdString(), outline)) roll_->set_outline(std::move(outline));
  }

  void export_ustx() {
    const std::string source = editor_->toPlainText().toStdString();
    const auto song = lvce::lang::compile(source);
    if (song.has_errors()) {
      apply();  // lists the errors
      return;
    }
    const QFileInfo info(path_);
    const QString suggested = path_.isEmpty() ? QString("song.ustx") : info.dir().filePath(info.completeBaseName() + ".ustx");
    const auto path = QFileDialog::getSaveFileName(this, "Export to OpenUtau", suggested, "OpenUtau project (*.ustx)");
    if (path.isEmpty()) return;
    lvce::app::UstxOptions options;
    options.name = QFileInfo(path).completeBaseName().toStdString();
    options.singer = QDir(setting("bank")).dirName().toStdString();
    if (options.singer == ".") options.singer.clear();  // no voicebank chosen
    const auto made = lvce::app::to_ustx(song.project, options);
    QSaveFile file(path);
    const auto size = static_cast<qint64>(made.text.size());
    if (!file.open(QIODevice::WriteOnly) || file.write(made.text.data(), size) != size || !file.commit()) {
      statusBar()->showMessage("Could not write " + QDir::toNativeSeparators(path), 8000);
      return;
    }
    messages_->clear();
    editor_->set_problems({});
    for (const auto& w : made.warnings) messages_->addItem("export: " + QString::fromStdString(w));
    messages_->setVisible(messages_->count() > 0);
    statusBar()->showMessage("Exported " + QDir::toNativeSeparators(path), 8000);
  }

  // ---- settings ---------------------------------------------------------------------------
  QString setting(const char* key) const { return QSettings().value(key).toString(); }
  void set_setting(const char* key, const QString& value) {
    QSettings().setValue(key, value);
    session_.reset();  // reopened by the next build (a running build keeps its own reference)
    statusBar()->showMessage("Setting saved; press Play or Apply changes", 5000);
  }
  void choose(const char* key, bool folder, const QString& title) {
    const auto picked = folder ? QFileDialog::getExistingDirectory(this, title, setting(key))
                               : QFileDialog::getOpenFileName(this, title, setting(key));
    if (!picked.isEmpty()) set_setting(key, picked);
  }

  // ---- rendering --------------------------------------------------------------------------
  void report(const QString& text) {
    messages_->clear();
    messages_->addItem(text);
    messages_->show();
  }

  // After a pause in typing: underlines errors and redraws the piano roll (or, while playing with
  // "Apply automatically" on, renders the new text).
  void preview() {
    const int revision = editor_->document()->revision();
    if (revision == checked_revision_) return;
    checked_revision_ = revision;
    const auto check = lvce::app::check_source(editor_->toPlainText().toStdString());
    if (!check.finished) return;  // too long to check as you type; Play still reports errors
    if (!check.errors.empty()) {
      std::vector<lvce::gui::Editor::Problem> problems;
      for (const auto& e : check.errors) {
        problems.push_back({static_cast<int>(e.line), static_cast<int>(e.column), true, QString::fromStdString(e.text)});
      }
      editor_->set_problems(problems);
      typing_error_ = "line " + QString::number(check.errors.front().line) + ": " + QString::fromStdString(check.errors.front().text);
      statusBar()->showMessage(typing_error_);
      return;
    }
    if (!typing_error_.isEmpty()) {  // the errors are gone
      typing_error_.clear();
      editor_->set_problems({});
      messages_->clear();
      messages_->setVisible(false);
      statusBar()->clearMessage();
    }
    if (!playing_) roll_->set_outline(check.outline);
    else if (auto_apply_->isChecked() && revision != playing_revision_) apply();
  }

  void apply() {
    if (busy_) {
      again_ = true;  // render once more when the running build is done
      return;
    }
    if (!session_) {
      lvce::app::SessionSettings s;
      QString bank = settings_override_bank_.isEmpty() ? setting("bank") : settings_override_bank_;
      s.bank = to_path(bank);
      if (!smoke_) {
        s.resampler = to_path(setting("resampler"));
        s.work_dir = to_path(setting("work"));
      }
      auto opened = lvce::app::Session::open(s);
      if (!opened) {
        report(QString::fromStdString(opened.error()) + " (see the Settings menu)");
        want_play_ = false;
        export_to_.clear();
        if (smoke_) QApplication::exit(1);
        return;
      }
      session_ = std::move(*opened);
    }
    busy_ = true;
    streaming_ = false;
    building_revision_ = editor_->document()->revision();
    building_export_ = !export_to_.isEmpty();
    statusBar()->showMessage("Rendering…");
    worker_ = std::jthread([this, session = session_, source = editor_->toPlainText().toStdString(),
                            name = path_.toStdString()](std::stop_token stop) {
      const auto began = std::chrono::steady_clock::now();
      auto build = std::make_shared<lvce::app::Build>(session->build(source, name, stop, [this, began](lvce::app::Progress p) {
        const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        auto shared = std::make_shared<lvce::app::Progress>(std::move(p));
        QMetaObject::invokeMethod(this, [this, shared, elapsed] { progressed(*shared, elapsed); }, Qt::QueuedConnection);
      }));
      if (stop.stop_requested()) return;
      QMetaObject::invokeMethod(this, [this, build] { finished(*build); }, Qt::QueuedConnection);
    });
  }

  // Part of the song is rendered. Play may start on it; later parts, and then the finished song, are
  // put in its place without a break, as everything already heard is the same.
  void progressed(const lvce::app::Progress& p, double elapsed) {
    if (!busy_ || export_to_.size() > 0) return;
    if (streaming_ && playing_) {
      player_.set_clip(p.build.clip);
      current_ = p.build.clip;
      return;
    }
    if (!want_play_ || playing_ || start_at_ > 0 || !lvce::app::can_start_playing(p.ready_s, p.total_s, elapsed)) return;
    player_.stop();
    player_.set_clip(p.build.clip);
    player_.set_loop(0, loop_->isChecked() ? p.build.clip->frames() : 0);
    current_ = p.build.clip;
    zero_ = p.build.zero;
    playing_revision_ = building_revision_;
    playing_notes_ = p.build.outline.notes;
    roll_->set_outline(p.build.outline);
    start();
    streaming_ = playing_;
    if (playing_) statusBar()->showMessage("Playing while the rest is rendered…");
  }

  void finished(const lvce::app::Build& build) {
    busy_ = false;
    messages_->clear();
    std::vector<lvce::gui::Editor::Problem> problems;
    for (const auto& m : build.messages) {
      const char* kind = m.severity == lvce::app::Message::Severity::Error     ? "error"
                         : m.severity == lvce::app::Message::Severity::Warning ? "warning"
                                                                               : "note";
      QString text = QString(kind) + ": " + QString::fromStdString(m.text);
      if (m.line > 0) text = "line " + QString::number(m.line) + ": " + text;
      auto* item = new QListWidgetItem(text, messages_);
      if (m.severity == lvce::app::Message::Severity::Error) item->setForeground(lvce::gui::theme::coral);
      else if (m.severity == lvce::app::Message::Severity::Warning) item->setForeground(lvce::gui::theme::sand);
      item->setData(Qt::UserRole, m.line);
      item->setData(Qt::UserRole + 1, m.column);
      if (m.line > 0 && m.severity != lvce::app::Message::Severity::Note) {
        problems.push_back({static_cast<int>(m.line), static_cast<int>(m.column),
                            m.severity == lvce::app::Message::Severity::Error, QString::fromStdString(m.text)});
      }
    }
    // Places refer to the text that was built; after further typing the next build marks them.
    if (editor_->document()->revision() == building_revision_) editor_->set_problems(problems);
    messages_->setVisible(messages_->count() > 0);
    if (!build.outline.notes.empty() && (!playing_ || build.complete)) roll_->set_outline(build.outline);
    // While something plays, a version with holes does not replace the last good one.
    const bool streamed = std::exchange(streaming_, false) && playing_;
    if (build.clip && (build.complete || !playing_ || streamed)) {
      if (streamed) {
        player_.set_clip(build.clip);
      } else if (playing_) {
        lvce::audio::swap_clip(player_, build.clip, {zero_, build.zero, loop_->isChecked()},
                               [] { std::this_thread::sleep_for(std::chrono::milliseconds(2)); });
      } else {
        player_.stop();  // forget where the last one ended
        player_.set_clip(build.clip);
        if (start_at_ > 0) player_.seek(build.zero + static_cast<std::uint64_t>(start_at_ * lvce::app::Session::kSampleRate));
        player_.set_loop(0, loop_->isChecked() ? build.clip->frames() : 0);
      }
      current_ = build.clip;
      playing_revision_ = building_revision_;
      playing_notes_ = build.outline.notes;
      zero_ = build.zero;
      statusBar()->showMessage(QString("Ready: %1 rendered, %2 from cache").arg(build.rendered).arg(build.cached), 5000);
      if (want_play_) start();
    } else {
      statusBar()->showMessage(playing_ ? "Still playing the last good version" : "Nothing to play", 5000);
      want_play_ = false;
    }
    if (building_export_) write_export(build);
    if (smoke_) {
      std::printf("frames=%llu complete=%d messages=%zu\n",
                  static_cast<unsigned long long>(build.clip ? build.clip->frames() : 0), build.complete ? 1 : 0, build.messages.size());
      QApplication::processEvents();  // let the message list take its place before the picture
      if (!picture.isEmpty()) grab().save(picture);
      QApplication::exit(build.clip && build.complete ? 0 : 1);
    }
    if (std::exchange(again_, false) || (!building_export_ && !export_to_.isEmpty())) apply();
  }

  // ---- transport --------------------------------------------------------------------------
  void play() {
    want_play_ = true;
    apply();  // always render what is in the editor now
  }
  void start() {
    want_play_ = false;
    if (smoke_ || !open_device()) return;
    player_.play();
    playing_ = true;
  }
  void stop() {
    want_play_ = false;
    streaming_ = false;
    playing_ = false;
    start_at_ = 0;
    player_.stop();
  }
  // While playing, jumps there; otherwise Play starts there.
  void seek(double seconds) {
    if (playing_) player_.seek(zero_ + static_cast<std::uint64_t>(seconds * lvce::app::Session::kSampleRate));
    else start_at_ = seconds;
  }
  bool open_device() {
    if (device_) return true;
    QString why = "this build has no audio output (PortAudio was not found)";
    for (auto* make : {&lvce::audio::make_portaudio_device, &lvce::audio::make_rtaudio_device}) {
      auto device = make();
      if (!device) continue;
      lvce::audio::StreamConfig cfg;
      cfg.sample_rate = lvce::app::Session::kSampleRate;
      cfg.channels = 2;
      cfg.frames_per_buffer = 512;
      auto ok = device->open(cfg, player_.callback());
      if (ok) ok = device->start();
      if (ok) {
        device_ = std::move(device);
        return true;
      }
      why = QString::fromStdString(ok.error());
    }
    report("cannot play: " + why);
    return false;
  }
  void update_time() {
    player_.collect();
    if (playing_ && player_.finished()) playing_ = false;
    const double s = playing_ ? (static_cast<double>(player_.position()) - static_cast<double>(zero_)) / lvce::app::Session::kSampleRate : start_at_;
    // Lines only match the audio while the text is what was rendered.
    std::vector<std::pair<int, int>> sounding;
    if (playing_ && editor_->document()->revision() == playing_revision_) {
      for (const auto& n : playing_notes_) {
        const std::pair<int, int> place{static_cast<int>(n.line), static_cast<int>(n.column)};
        if (n.line > 0 && s >= n.start_s && s < n.end_s && std::find(sounding.begin(), sounding.end(), place) == sounding.end()) {
          sounding.push_back(place);
        }
      }
    }
    editor_->set_sounding(std::move(sounding));
    time_->setText(QString("%1 %2 s%3").arg(playing_ ? "▶" : "■").arg(std::max(0.0, s), 0, 'f', 1).arg(loop_->isChecked() ? "  ·  loop" : ""));
    roll_->set_position(std::max(0.0, s), playing_);
  }
  void jump(const QListWidgetItem* item, bool focus) {
    jump(item->data(Qt::UserRole).toInt(), item->data(Qt::UserRole + 1).toInt(), focus);
  }
  void copy_messages(bool all) {
    QStringList lines;
    for (int i = 0; i < messages_->count(); ++i) {
      if (all || messages_->item(i)->isSelected()) lines << messages_->item(i)->text();
    }
    if (!lines.isEmpty()) QApplication::clipboard()->setText(lines.join('\n'));
  }
  // Which track the piano roll shows. Filled when opened, since tracks follow the song.
  void build_track_menu(QMenu* menu) {
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
      menu->clear();
      const auto& names = roll_->tracks();
      const bool chosen = std::find(names.begin(), names.end(), roll_->shown_track()) != names.end();
      const auto entry = [this, menu](const QString& text, const std::string& name, bool checked) {
        auto* a = menu->addAction(text, this, [this, name] { roll_->show_track(name); });
        a->setCheckable(true);
        a->setChecked(checked);
        return a;
      };
      entry("&All tracks", {}, !chosen);
      for (std::size_t i = 0; i < names.size(); ++i) {
        QPixmap swatch(12, 12);
        swatch.fill(lvce::gui::PianoRoll::track_colour(i));
        entry(QString::fromStdString(names[i]), names[i], names[i] == roll_->shown_track())->setIcon(swatch);
      }
    });
  }
  void jump(int line, int column_1based, bool focus = true) {
    if (line <= 0) return;
    const auto block = editor_->document()->findBlockByNumber(line - 1);
    if (!block.isValid()) return;
    QTextCursor c(block);
    // Columns count code points; the cursor counts UTF-16 units.
    const auto points = block.text().toUcs4();
    const int column = std::clamp(column_1based - 1, 0, static_cast<int>(points.size()));
    c.setPosition(block.position() + static_cast<int>(QString::fromUcs4(reinterpret_cast<const char32_t*>(points.constData()), column).size()));
    editor_->setTextCursor(c);
    if (focus) editor_->setFocus();
  }

  lvce::gui::Editor* editor_ = nullptr;
  QListWidget* messages_ = nullptr;
  lvce::gui::PianoRoll* roll_ = nullptr;
  int default_text_size_ = 10;
  QLabel* time_ = nullptr;
  QAction* loop_ = nullptr;
  QAction* auto_apply_ = nullptr;
  int checked_revision_ = -1;
  QString typing_error_;  // the first error found while typing; empty when there is none
  QString path_;
  QString settings_override_bank_;
  QString export_to_;  // set while an export waits for its build
  bool building_export_ = false;
  int building_revision_ = 0;
  int playing_revision_ = -1;
  std::vector<lvce::app::OutlineNote> playing_notes_;
  double start_at_ = 0;  // where Play starts, in seconds of musical time

  std::shared_ptr<lvce::app::Session> session_;
  lvce::audio::Player player_;
  std::unique_ptr<lvce::audio::AudioDevice> device_;  // destroyed before player_
  std::shared_ptr<const lvce::audio::Clip> current_;
  std::uint64_t zero_ = 0;
  bool playing_ = false;
  bool want_play_ = false;
  bool busy_ = false;
  bool again_ = false;
  bool streaming_ = false;  // playing a build that is still rendering
  bool smoke_ = false;
  std::jthread worker_;
};

}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setOrganizationName("LVCE");
  QApplication::setApplicationName("LVCE");
  QApplication::setWindowIcon(QIcon(":/logo.png"));
  lvce::gui::theme::apply(app);
  MainWindow window;
  window.show();
  const QStringList args = QApplication::arguments();
  if ((args.size() == 3 || args.size() == 4) && args[1] == "--smoke") {
    if (args.size() == 4) window.picture = args[3];
    QTimer::singleShot(0, &window, [&] { window.smoke(args[2]); });
  } else if (args.size() > 1) {
    window.load(args[1]);
  } else {
    window.load_last();
  }
  return app.exec();
}
