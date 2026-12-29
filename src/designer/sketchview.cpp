#include "sketchview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

SketchView::SketchView(bool metric, QWidget* parent)
	: QWidget(parent), m_metric(metric)
{
	setMinimumSize(380, 360);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	setCursor(Qt::OpenHandCursor);
	setToolTip("Drag to turn it, roll the wheel to zoom, double-click for the first view.");
	m_wait.setSingleShot(true);
	m_wait.setInterval(120);		// While a number is typed or a wheel rolled.
	connect(&m_wait, &QTimer::timeout, this, &SketchView::Start);
}

SketchView::~SketchView()
{
	Finish();
}

void SketchView::Show(const PlanGenSettings& settings)
{
	m_next = settings;
	m_next.tries = 1;
	m_next.builds = 0;
	m_next.keepDesigns = false;
	m_next.shapeOnly = true;
	m_wanted = true;
	m_wait.start();
	update();
}

void SketchView::Finish()
{
	m_wait.stop();
	m_wanted = false;
	if(m_thread.joinable())
		m_thread.join();
	m_running = false;
}

void SketchView::ShowNow()
{
	const PlanGenSettings next = m_next;
	Finish();
	Show(next);
	m_wait.stop();
	Start();
	if(m_thread.joinable())
		m_thread.join();
	Take();
}

void SketchView::Start()
{
	if(m_running || !m_wanted)
		return;		// The one being made starts the next when it is done.
	if(m_thread.joinable())
		m_thread.join();
	m_wanted = false;
	m_running = true;
	m_making = m_next;
	m_thread = std::thread([this]() {
		const PlanGenResult res = GeneratePlan(m_making);
		m_made = res.ok ? MakePlanSketch(res.plan) : PlanSketch();
		m_madeError = res.ok ? QString() : res.error;
		m_madeDecks = res.plan.Decks();
		QMetaObject::invokeMethod(this, [this]() { Take(); }, Qt::QueuedConnection);
	});
	update();
}

void SketchView::Take()
{
	if(!m_running)
		return;		// Taken already, or stopped.
	if(m_thread.joinable())
		m_thread.join();
	m_running = false;
	m_sketch = m_made;
	m_error = m_madeError;
	m_seed = m_making.seed;
	m_decks = m_madeDecks;
	update();
	if(m_wanted && !m_wait.isActive())
		Start();
}

void SketchView::paintEvent(QPaintEvent*)
{
	QPainter p(this);
	const QColor back(18, 20, 26);
	p.fillRect(rect(), back);
	const int line = p.fontMetrics().height(), pad = 8;
	const int bottom = line * 3 + pad * 3;
	const QRect view(0, line + pad, width(), qMax(20, height() - bottom - line - pad));
	if(!m_sketch.IsEmpty())
		p.drawImage(view.topLeft(), DrawPlanSketch(m_sketch, view.size(), m_yaw, m_pitch, m_zoom, back));
	p.setPen(QColor(200, 205, 212));
	const QRect top(pad, pad / 2, width() - 2 * pad, line);
	p.drawText(top, Qt::AlignLeft, "Simplified preview");
	if(m_running || m_wanted)
		p.drawText(top, Qt::AlignRight, "drawing...");
	if(m_sketch.IsEmpty())
	{
		if(!m_running && !m_wanted)
			p.drawText(view, Qt::AlignCenter | Qt::TextWordWrap, m_error.isEmpty() ? QString("Nothing to show") : m_error);
		return;
	}
	const QVector3D box = m_sketch.high - m_sketch.low;
	auto one = [this](double feet) { return QString::number(qRound(m_metric ? feet * .3048 : feet)); };
	int y = height() - bottom + pad;
	p.drawText(QRect(pad, y, width() - 2 * pad, line), Qt::AlignLeft, QString("Seed %1: %2 x %3 x %4 %5, %6 deck%7")
			.arg(m_seed).arg(one(box.x()), one(box.y()), one(box.z()), m_metric ? "m" : "ft").arg(m_decks)
			.arg(m_decks == 1 ? "" : "s"));
	// Its colours, the most used first; the widths tell how much of each.
	y += line + pad;
	QList<SketchColour> shown = m_sketch.colours.mid(0, 7);
	double all = 0;
	for(const SketchColour& c : shown)
		all += std::sqrt(c.share) + .12;
	double x = pad;
	for(const SketchColour& c : shown)
	{
		const double w = (width() - 2 * pad) * (std::sqrt(c.share) + .12) / all;
		p.fillRect(QRectF(x, y, w - 3, line + pad), c.colour);
		p.setPen(c.colour.lightness() > 120 ? Qt::black : Qt::white);
		p.drawText(QRectF(x + 4, y, w - 11, line + pad), Qt::AlignLeft | Qt::AlignVCenter,
				p.fontMetrics().elidedText(c.name, Qt::ElideRight, int(w - 11)));
		x += w;
	}
}

void SketchView::mousePressEvent(QMouseEvent* event)
{
	m_last = event->pos();
}

void SketchView::mouseMoveEvent(QMouseEvent* event)
{
	if(!(event->buttons() & Qt::LeftButton))
		return;
	const QPoint d = event->pos() - m_last;
	m_last = event->pos();
	m_yaw = std::fmod(m_yaw - d.x() * .5 + 720, 360);
	m_pitch = qBound(-30.0, m_pitch + d.y() * .4, 90.0);
	update();
}

void SketchView::wheelEvent(QWheelEvent* event)
{
	m_zoom = qBound(.5, m_zoom * std::pow(1.0015, event->angleDelta().y()), 8.0);
	event->accept();
	update();
}

void SketchView::mouseDoubleClickEvent(QMouseEvent*)
{
	m_yaw = 40;
	m_pitch = 25;
	m_zoom = 1;
	update();
}
