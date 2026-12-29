/*
 * sketchview.h
 *
 * The Generate window's simplified preview (sketch.h): the shape and colours
 * the settings give for a seed, drawn again whenever they change. The plan is
 * made in a thread of its own, so the window stays quick for the biggest
 * designs; only one is made at a time, the last one asked for.
 */
#ifndef SHIPGEN_SKETCHVIEW_H
#define SHIPGEN_SKETCHVIEW_H

#include <QTimer>
#include <QWidget>
#include <thread>

#include "plangen.h"
#include "sketch.h"

class SketchView : public QWidget
{
	Q_OBJECT

public:
	explicit SketchView(bool metric, QWidget* parent = 0);
	~SketchView();

	// Shows these settings' design (their seed, one try) in a moment.
	void Show(const PlanGenSettings& settings);
	// Stops, and waits for the one being made: before the generator runs.
	void Finish();
	// For pictures: makes the one asked for now and waits for it.
	void ShowNow();

	QSize sizeHint() const override { return QSize(520, 560); }

protected:
	void paintEvent(QPaintEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;
	void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
	void Start();
	void Take();

	bool			m_metric;
	PlanGenSettings	m_next, m_making;
	bool			m_wanted = false;		// m_next is to be made.
	bool			m_running = false;
	std::thread		m_thread;
	PlanSketch		m_made;					// The thread's, until Take().
	QString			m_madeError;
	int				m_madeDecks = 0;
	PlanSketch		m_sketch;
	QString			m_error;
	quint32			m_seed = 0;
	int				m_decks = 0;
	QTimer			m_wait;
	double			m_yaw = 40, m_pitch = 25, m_zoom = 1;
	QPoint			m_last;
};

#endif
