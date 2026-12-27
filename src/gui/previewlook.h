//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - OpenShores' "Experimental" graphics style for the 3D view.
//
// What the game does after drawing the scene (AuExpPost, ExpTone.f.glsl,
// ExpPsf*.glsl, ExpHist*.glsl in the OpenShores source, (c) 2026 OpenShores,
// commit c6bf709): the picture as linear light, the exposure from its
// histogram, bloom, exposure by neighbourhood, and the AgX tone curve.
// With the game's default settings. Left out: the star sky, streaks from very
// bright suns, sun shafts and lens flare, none of which this view shows a
// source for, and the slow adaption of the eye (it adapts at once).
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#ifndef SHIPGEN_PREVIEWLOOK_H
#define SHIPGEN_PREVIEWLOOK_H

#include <QSize>
#include <QVector>
#include <functional>

class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;

// The game's exposure for a picture's linear brightnesses (ExpHist,
// ExpHistCand and ExpHistAdapt): what the picture is multiplied by.
float ExperimentalExposure(const QVector<float>& luminances, float veilK);

class ExperimentalPost
{
public:
	ExperimentalPost();
	~ExperimentalPost();		// With the context current.

	// Has 'draw' draw the scene (told how much what glows is held back, as
	// it depends on the exposure), and puts the finished picture into
	// 'target'. False when the driver cannot: then nothing was drawn.
	bool	Paint(unsigned int target, const QSize& size, const std::function<void(float glowLock)>& draw);
	float	Exposure() const { return m_exposure; }

private:
	bool	Prepare(const QSize& size);
	void	FreeTargets();
	void	Pass(QOpenGLShaderProgram* program, QOpenGLFramebufferObject* source, unsigned int target, const QSize& size);

	QOpenGLShaderProgram*		m_down = 0;		// Half size, as linear light.
	QOpenGLShaderProgram*		m_tone = 0;
	QOpenGLVertexArrayObject*	m_vao = 0;
	QOpenGLFramebufferObject*	m_scene = 0;	// With samples.
	QOpenGLFramebufferObject*	m_plain = 0;	// The same, resolved.
	QOpenGLFramebufferObject*	m_half = 0;		// Linear, with every smaller size.
	QOpenGLFramebufferObject*	m_small = 0;	// A sixteenth, for the histogram.
	QSize						m_size;
	bool						m_failed = false;
	float						m_exposure = 1.f;
	float						m_weights[8];	// Of the bloom's sizes.
	float						m_veil = 0.f;
};

#endif // SHIPGEN_PREVIEWLOOK_H
