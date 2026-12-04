//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen designer - texture compression picker with a preview (#26).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "texcompressdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>

#include "texcompress.h"

namespace
{

// The image on a checkerboard (so transparency shows), enlarged without
// smoothing so each pixel can be seen.
QPixmap Shown(const QImage& image, int zoom)
{
	if(image.isNull())
		return QPixmap();
	const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
	QPixmap pix(argb.width() * zoom, argb.height() * zoom);
	QPainter painter(&pix);
	const int cell = 8;
	for(int y = 0; y < pix.height(); y += cell)
		for(int x = 0; x < pix.width(); x += cell)
			painter.fillRect(x, y, cell, cell, ((x / cell + y / cell) & 1) ? QColor(200, 200, 200) : QColor(240, 240, 240));
	painter.drawImage(QRect(0, 0, pix.width(), pix.height()), argb);
	return pix;
}

QString Kb(qint64 bytes)
{
	const double kb = bytes / 1024.0;
	return kb < 10 ? QString::number(kb, 'f', 1) + " KB" : QString::number(qRound(kb)) + " KB";
}

} // namespace

bool PickTextureCompression(QWidget* parent, const QImage& image, const QString& title, QString& key,
		bool allowDefault, const QString& planKey, bool allowAuto)
{
	QDialog dialog(parent);
	dialog.setWindowTitle(title);
	QVBoxLayout* layout = new QVBoxLayout(&dialog);

	QHBoxLayout* top = new QHBoxLayout;
	QComboBox* mode = new QComboBox;
	if(allowDefault)
		mode->addItem(QString("As the plan: %1").arg(TexCompressionLabel(planKey)), QString());
	if(allowAuto)
		mode->addItem(TexCompressionLabel("auto"), QString("auto"));
	for(const QString& k : TexCompressionKeys())
		mode->addItem(TexCompressionLabel(k), k);
	QCheckBox* dither = new QCheckBox("Dither (no banding in gradients)");
	dither->setToolTip("Mixes palette colours in a fine pattern where a colour falls between two, so gradients stay "
			"smooth. Off: flat areas of colour, sharper for patterns and lines.");
	QComboBox* zoom = new QComboBox;
	for(int z : { 1, 2, 3, 4, 6, 8 })
		zoom->addItem(QString("%1x").arg(z), z);
	zoom->setCurrentIndex(image.width() <= 128 ? 3 : 1);
	top->addWidget(new QLabel("Compression:"));
	top->addWidget(mode, 1);
	top->addWidget(dither);
	top->addWidget(new QLabel("Zoom:"));
	top->addWidget(zoom);
	layout->addLayout(top);

	QLabel* help = new QLabel;
	help->setWordWrap(true);
	layout->addWidget(help);

	QGridLayout* grid = new QGridLayout;
	QLabel* beforeHead = new QLabel("<b>As it is</b>");
	QLabel* afterHead = new QLabel("<b>As stored in the blueprint</b>");
	QLabel* beforePic = new QLabel;
	QLabel* afterPic = new QLabel;
	QLabel* beforeInfo = new QLabel;
	QLabel* afterInfo = new QLabel;
	beforeInfo->setWordWrap(true);
	afterInfo->setWordWrap(true);
	QScrollArea* beforeScroll = new QScrollArea;
	QScrollArea* afterScroll = new QScrollArea;
	beforeScroll->setWidget(beforePic);
	afterScroll->setWidget(afterPic);
	for(QScrollArea* s : { beforeScroll, afterScroll })
	{
		s->setMinimumSize(300, 300);
		s->setAlignment(Qt::AlignCenter);
	}
	// The two views scroll together, so the same pixels are side by side.
	for(int i = 0; i < 2; ++i)
	{
		QScrollArea* a = i ? afterScroll : beforeScroll;
		QScrollArea* b = i ? beforeScroll : afterScroll;
		QObject::connect(a->horizontalScrollBar(), &QScrollBar::valueChanged, b->horizontalScrollBar(), &QScrollBar::setValue);
		QObject::connect(a->verticalScrollBar(), &QScrollBar::valueChanged, b->verticalScrollBar(), &QScrollBar::setValue);
	}
	grid->addWidget(beforeHead, 0, 0);
	grid->addWidget(afterHead, 0, 1);
	grid->addWidget(beforeScroll, 1, 0);
	grid->addWidget(afterScroll, 1, 1);
	grid->addWidget(beforeInfo, 2, 0);
	grid->addWidget(afterInfo, 2, 1);
	grid->setRowStretch(1, 1);
	layout->addLayout(grid, 1);

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);

	// The current choice in the list.
	const QString start = key;
	int at = mode->findData(TexCompressionBase(start));
	mode->setCurrentIndex(qMax(0, at));
	dither->setChecked(TexCompressionDithers(start));

	const QImage original = image;
	const qint64 originalStream = TextureStreamBytes(original);
	auto chosen = [&]() {
		QString k = mode->currentData().toString();
		if(TexCompressionHasPalette(k) && !dither->isChecked())
			k += "-flat";
		return k;
	};
	auto update = [&]() {
		QString k = chosen();
		// What "as the plan" and "auto" come to, for the picture.
		QString shown = k.isEmpty() ? planKey : k;
		const bool autoKey = shown == "auto";
		if(autoKey)
			shown = "full";
		const QString base = TexCompressionBase(shown);
		dither->setEnabled(TexCompressionHasPalette(k.isEmpty() ? QString() : TexCompressionBase(k)));
		help->setText(TexCompressionHelp(k.isEmpty() ? planKey : k));
		const int z = zoom->currentData().toInt();
		const QImage small = CompressTexture(original, shown);
		beforePic->setPixmap(Shown(original, z));
		beforePic->resize(beforePic->pixmap()->size());
		afterPic->setPixmap(Shown(small, z));
		afterPic->resize(afterPic->pixmap()->size());
		beforeInfo->setText(QString("%1.\nIn the blueprint file: %2.").arg(DescribeTexture(original))
				.arg(Kb(originalStream)));
		QString after = QString("%1.\nIn the blueprint file: %2.").arg(DescribeTexture(small))
				.arg(Kb(TextureStreamBytes(small)));
		if(original.sizeInBytes() > 0 && base != "full")
			after += QString("\nSaves %1 of the size limit (%2 % of full colour).")
					.arg(Kb(qMax<qint64>(0, original.convertToFormat(QImage::Format_ARGB32).sizeInBytes()
							- small.sizeInBytes())))
					.arg(qRound(100.0 * small.sizeInBytes() / original.convertToFormat(QImage::Format_ARGB32).sizeInBytes()));
		if(autoKey)
			after += "\nAutomatic: shown in full colour; 256 colours if the blueprint comes near the size limit.";
		afterInfo->setText(after);
	};
	QObject::connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, update);
	QObject::connect(dither, &QCheckBox::toggled, &dialog, update);
	QObject::connect(zoom, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, update);
	update();
	dialog.resize(820, 620);
	if(dialog.exec() != QDialog::Accepted)
		return false;
	key = chosen();
	return true;
}
