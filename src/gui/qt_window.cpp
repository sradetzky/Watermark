#include "gui/qt_window.h"
#include "app/jobs.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTabBar>
#include <QThread>
#include <QVBoxLayout>
#include <atomic>
#include <limits>

namespace watermark::gui {
namespace {
QComboBox* choice(const QStringList& items, int index = 0) {
    auto box = new QComboBox;
    box->addItems(items);
    box->setCurrentIndex(index);
    return box;
}
QSpinBox* number(int low, int high, int value) {
    auto box = new QSpinBox;
    box->setRange(low, high);
    box->setValue(value);
    return box;
}
QHBoxLayout* row(std::initializer_list<QWidget*> controls) {
    auto layout = new QHBoxLayout;
    for (auto control : controls) { layout->addWidget(control); }
    return layout;
}
QPushButton* browse(QLineEdit* field, bool folder = false) {
    auto button = new QPushButton(folder ? "Folder…" : "File…");
    QObject::connect(button, &QPushButton::clicked, field, [field, folder] {
        const auto path = folder ? QFileDialog::getExistingDirectory(field, "Choose folder") :
                                   QFileDialog::getOpenFileName(field, "Choose file");
        if (!path.isEmpty()) { field->setText(path); }
    });
    return button;
}

class Window final : public QWidget {
    QWidget* settings = new QWidget;
    QTabBar* mode = new QTabBar;
    QLineEdit* identity = new QLineEdit;
    QLineEdit* input = new QLineEdit;
    QLineEdit* output = new QLineEdit;
    QCheckBox* manifest = new QCheckBox("Use mark.json");
    QCheckBox* recursive = new QCheckBox("Include subfolders");
    QCheckBox* force = new QCheckBox("Force rewrite");
    QComboBox* key_mode = choice({"Watermark identity", "Passphrase", "Key file"});
    QLineEdit* key = new QLineEdit;
    QComboBox* strength = choice({"Low", "Default", "High"}, 1);
    QComboBox* format = choice({"PNG", "JPEG"});
    QSpinBox* quality = number(1, 100, 90);
    QGroupBox* visible = new QGroupBox("Visible watermark");
    QComboBox* ink = choice({"Black", "White", "Artwork"});
    QComboBox* position = choice({"Bottom right", "Bottom left", "Top right", "Top left", "Center", "Top center", "Bottom center"});
    QSpinBox* size_percent = number(1, 50, 15);
    QSpinBox* opacity = number(1, 100, 50);
    QSpinBox* padding = number(-1, std::numeric_limits<int>::max(), -1);
    QPushButton* run = new QPushButton;
    QPushButton* cancel = new QPushButton("Cancel");
    QPushButton* save = new QPushButton("Export CSV…");
    QProgressBar* progress = new QProgressBar;
    QPlainTextEdit* log = new QPlainTextEdit;
    std::atomic<bool> cancelled{false};
    bool closing = false;
    std::unique_ptr<QThread> worker;
    app::Job last_job;
    std::string csv;

public:
    Window() {
        setWindowTitle("Watermark");
        resize(780, 600);
        auto layout = new QVBoxLayout(this);
        auto fields = new QVBoxLayout(settings);
        fields->setContentsMargins(0, 0, 0, 0);
        mode->addTab("Embed"); mode->addTab("Detect");
        fields->addWidget(mode);
        auto form = new QFormLayout;
        fields->addLayout(form);
        identity->setObjectName("identity"); input->setObjectName("input"); output->setObjectName("output");
        run->setObjectName("run"); ink->setObjectName("ink"); cancel->setObjectName("cancel");
        form->addRow("Watermark image", row({identity, browse(identity), manifest}));
        form->addRow("Image or folder", row({input, browse(input), browse(input, true)}));
        auto output_row = row({output, browse(output, true)});
        form->addRow("Output folder", output_row);
        auto key_file = browse(key);
        form->addRow("Key", row({key_mode, key, key_file}));
        form->addRow("Options", row({recursive, force}));
        auto format_row = row({strength, new QLabel("Format"), format, new QLabel("JPEG quality"), quality});
        form->addRow("Strength", format_row);
        fields->addWidget(visible);
        visible->setCheckable(true); visible->setChecked(false);
        padding->setSpecialValueText("Auto (2%)");
        auto stamp = new QFormLayout(visible);
        stamp->addRow("Position", row({position, new QLabel("Color"), ink}));
        stamp->addRow("Size %", row({size_percent, new QLabel("Opacity %"), opacity, new QLabel("Padding px"), padding}));
        layout->addWidget(settings);
        layout->addLayout(row({run, cancel, save}));
        layout->addWidget(progress); layout->addWidget(log, 1);
        log->setReadOnly(true); cancel->setEnabled(false); save->setEnabled(false);
        const auto switch_mode = [this, form, output_row, format_row](int index) {
            const bool embed = index == 0;
            form->setRowVisible(output_row, embed);
            form->setRowVisible(format_row, embed);
            visible->setVisible(embed); force->setVisible(embed);
            manifest->setVisible(!embed); save->setVisible(!embed);
            run->setText(embed ? "Embed" : "Detect");
        };
        const auto switch_key = [this, key_file](int index) {
            key->clear(); key->setVisible(index != 0); key_file->setVisible(index == 2);
            key->setEchoMode(index == 1 ? QLineEdit::Password : QLineEdit::Normal);
        };
        switch_mode(0); switch_key(0); quality->setEnabled(false);
        connect(mode, &QTabBar::currentChanged, this, switch_mode);
        connect(key_mode, &QComboBox::currentIndexChanged, this, switch_key);
        connect(format, &QComboBox::currentIndexChanged, this, [this](int index) { quality->setEnabled(index == 1); });
        connect(run, &QPushButton::clicked, this, [this] { start(); });
        connect(cancel, &QPushButton::clicked, this, [this] { cancelled = true; });
        connect(save, &QPushButton::clicked, this, [this] {
            const auto path = QFileDialog::getSaveFileName(this, "Export CSV", "report.csv", "CSV (*.csv)");
            if (path.isEmpty()) { return; }
            try {
                app::export_report(last_job, path.toStdString(), csv);
                log->appendPlainText("Report saved: " + path);
            } catch (const std::exception& error) { log->appendPlainText(QString::fromUtf8(error.what())); }
        });
    }
    ~Window() override {
        cancelled = true;
        if (worker) { worker->wait(); }
    }
private:
    void closeEvent(QCloseEvent* event) override {
        if (!worker) { event->accept(); return; }
        event->ignore(); closing = true; cancelled = true;
    }
    app::Job read_job() const {
        app::Job job;
        job.embedding = mode->currentIndex() == 0;
        job.automatic_report = false;
        if (!job.embedding && manifest->isChecked()) { job.mark = identity->text().toStdString(); }
        else { job.source = identity->text().toStdString(); }
        job.input = input->text().toStdString();
        job.recursive = recursive->isChecked();
        job.key_from_source = key_mode->currentIndex() == 0;
        if (key_mode->currentIndex() == 1) { job.parameters.passphrase = key->text().toStdString(); }
        if (key_mode->currentIndex() == 2) { job.key_file = key->text().toStdString(); }
        if (!job.embedding) { return job; }
        job.output = output->text().toStdString(); job.force = force->isChecked();
        job.parameters.strength = static_cast<Strength>(strength->currentIndex());
        job.format = format->currentIndex() == 0 ? ImageFormat::png : ImageFormat::jpeg;
        job.jpeg_quality = quality->value();
        if (visible->isChecked()) {
            job.visible_image = job.source;
            job.visible.position = static_cast<Position>(position->currentIndex());
            job.visible.ink = static_cast<VisibleInk>(ink->currentIndex());
            job.visible.opacity_percent = opacity->value(); job.visible.size_percent = size_percent->value();
            if (padding->value() >= 0) { job.visible.padding_px = padding->value(); }
        }
        return job;
    }
    void start() {
        if (worker) { return; }
        auto job = read_job();
        last_job = job; last_job.parameters.passphrase.clear();
        csv.clear(); log->clear(); progress->setRange(0, 0);
        settings->setEnabled(false); run->setEnabled(false); save->setEnabled(false); cancel->setEnabled(true);
        cancelled = false;
        job.parameters.cancelled = [this] { return cancelled.load(); };
        worker.reset(QThread::create([this, job = std::move(job)] {
            app::Summary summary;
            QString error;
            try {
                summary = app::run_job(job, [this](const app::Event& event) {
                    QMetaObject::invokeMethod(this, [this, event] {
                        log->appendPlainText(QString::fromStdString(event.message));
                        progress->setRange(0, static_cast<int>(event.total));
                        progress->setValue(static_cast<int>(event.completed));
                    }, Qt::QueuedConnection);
                });
            } catch (const OperationCancelled&) { summary.cancelled = true; }
            catch (const std::exception& e) { error = QString::fromUtf8(e.what()); }
            QMetaObject::invokeMethod(this, [this, summary = std::move(summary), error]() mutable {
                worker->wait(); worker.reset();
                if (!error.isEmpty()) { log->appendPlainText("Error: " + error); }
                else if (summary.cancelled) { log->appendPlainText("Cancelled"); }
                else { log->appendPlainText(QString("Completed: %1   Errors: %2").arg(summary.completed).arg(summary.errors)); }
                if (!last_job.embedding) { csv = std::move(summary.csv); }
                if (!progress->maximum()) { progress->setRange(0, 1); progress->setValue(0); }
                settings->setEnabled(true); run->setEnabled(true); cancel->setEnabled(false); save->setEnabled(!csv.empty());
                if (closing) { close(); }
            }, Qt::QueuedConnection);
        }));
        worker->start();
    }
};
}
std::unique_ptr<QWidget> make_window() { return std::make_unique<Window>(); }
} // namespace watermark::gui
