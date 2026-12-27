//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|
// shipgen - OpenShores' "Experimental" graphics style for the 3D view.
//-+---+---+---+---+---+---+---+---+---|---+---+---+---+---+---+-==+---+---+---|---+---+---+---+---+---+---+---+---+---+---+---+---|

#include "previewlook.h"

#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <algorithm>
#include <cmath>
#include <cstdio>

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

namespace
{
// The game's values (auexppost.cpp).
const float kEvMin = -16.f, kEvMax = 5.f;
const float kTarget = .3f, kDark = .8f, kFloor = .000012f;
const float kHiSurface = .003f, kHiLevel = 1.6f, kVeilMax = .03f;
const float kBloomMix = .1f;
const float kWeight[8] = { 1.f, .8f, .68f, .6f, .5f, .2f, .06f, .015f };

const char* kFullVertex =
	"#version 330\n"
	"out vec2 vUv;\n"
	"void main()\n"
	"{\n"
	"    vec2 p = vec2((gl_VertexID & 1) * 4.0 - 1.0, (gl_VertexID & 2) * 2.0 - 1.0);\n"
	"    vUv = p * 0.5 + 0.5;\n"
	"    gl_Position = vec4(p, 0.0, 1.0);\n"
	"}\n";

const char* kDownFragment =
	"#version 330\n"
	"uniform sampler2D uSource;\n"
	"in vec2 vUv;\n"
	"out vec4 result;\n"
	"vec3 tx(vec2 p) { return pow(clamp(texture(uSource, p).rgb, 0.0, 100.0), vec3(2.2)); }\n"
	"void main()\n"
	"{\n"
	"    vec2 t = 1.0 / vec2(textureSize(uSource, 0));\n"
	"    result = vec4(tx(vUv) * 0.5 + (tx(vUv + t) + tx(vUv - t) + tx(vUv + vec2(t.x, -t.y)) + tx(vUv + vec2(-t.x, t.y))) * 0.125, 1.0);\n"
	"}\n";

const char* kToneFragment =
	"#version 330\n"
	"uniform sampler2D uSource;\n"
	"uniform sampler2D uHalf;\n"		// Linear light, level k at 1/2^(k+1).
	"uniform float uWeights[8];\n"
	"uniform int uLevels;\n"
	"uniform float uExposure;\n"
	"in vec2 vUv;\n"
	"out vec4 result;\n"
	// A smooth look into one level (a cubic B-spline by four samples).
	"vec3 smoothLevel(int level)\n"
	"{\n"
	"    vec2 size = vec2(textureSize(uHalf, level));\n"
	"    vec2 q = vUv * size - 0.5, i = floor(q), f = q - i, f2 = f * f, f3 = f2 * f;\n"
	"    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0, w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0, w3 = f3 / 6.0;\n"
	"    vec2 w2 = 1.0 - w0 - w1 - w3, g0 = w0 + w1, g1 = w2 + w3;\n"
	"    vec2 h0 = (i - 0.5 + w1 / g0) / size, h1 = (i + 1.5 + w3 / g1) / size;\n"
	"    float l = float(level);\n"
	"    return g0.y * (g0.x * textureLod(uHalf, vec2(h0.x, h0.y), l).rgb + g1.x * textureLod(uHalf, vec2(h1.x, h0.y), l).rgb)\n"
	"         + g1.y * (g0.x * textureLod(uHalf, vec2(h0.x, h1.y), l).rgb + g1.x * textureLod(uHalf, vec2(h1.x, h1.y), l).rgb);\n"
	"}\n"
	"vec3 curve(vec3 x)\n"
	"{\n"
	"    const float crossover = 0.18, shoulderMax = 1.0 - crossover, contrast = 1.25, white = 16.29;\n"
	"    float toeA = (1.0 / crossover - 1.0) * pow(crossover, contrast);\n"
	"    float denom = pow(crossover, contrast) + toeA;\n"
	"    float slope = contrast * pow(crossover, contrast - 1.0) * toeA / (denom * denom);\n"
	"    float wv = (white - crossover) * (white - crossover) / shoulderMax * slope;\n"
	"    vec3 s = slope * (x - crossover);\n"
	"    s = s * (1.0 + (x - crossover) / wv) / (1.0 + s / shoulderMax) + crossover;\n"
	"    vec3 t = pow(x, vec3(contrast));\n"
	"    t = t / (t + toeA);\n"
	"    return mix(s, t, vec3(lessThan(x, vec3(crossover))));\n"
	"}\n"
	"vec3 agx(vec3 c)\n"
	"{\n"
	"    const mat3 inset = mat3(0.544814746488245, 0.140416948464053, 0.0888104196149096,\n"
	"        0.373787398372697, 0.754137554567394, 0.178871756420858,\n"
	"        0.0813978551390581, 0.105445496968552, 0.732317823964232);\n"
	"    const mat3 outset = mat3(1.96488741169489, -0.299313364904742, -0.164352742528393,\n"
	"        -0.855988495690215, 1.32639796461980, -0.238183969428088,\n"
	"        -0.108898916004672, -0.0270845997150571, 1.40253671195648);\n"
	"    c = min(curve(inset * max(c, 0.0)), vec3(1.0));\n"
	"    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
	"    c = pow(max(vec3(l) + (c - vec3(l)) * 1.2, 0.0), vec3(1.12));\n"
	"    return clamp(outset * c, 0.0, 1.0);\n"
	"}\n"
	"void main()\n"
	"{\n"
	"    const vec3 lum = vec3(0.2126, 0.7152, 0.0722);\n"
	"    vec3 bloom = vec3(0.0), wide = vec3(0.0);\n"
	"    float all = 0.0, wideAll = 0.0;\n"
	"    for(int k = 0; k < uLevels; ++k)\n"
	"    {\n"
	"        vec3 c = smoothLevel(k) * uWeights[k];\n"
	"        bloom += c;\n"
	"        all += uWeights[k];\n"
	"        if(k > 1)\n"
	"        {\n"
	"            wide += c;\n"
	"            wideAll += uWeights[k];\n"
	"        }\n"
	"    }\n"
	"    vec3 c = pow(clamp(texture(uSource, vUv).rgb, 0.0, 100.0), vec3(2.2));\n"
	"    c = mix(c, bloom / max(all, 1e-6), 0.1);\n"
	// The exposure of the neighbourhood (ExpPsfGather).
	"    float m = clamp(dot(wide, lum) / max(wideAll, 1e-6), 0.000012, 2.0 / uExposure);\n"
	"    float lw = log2(0.3 / m);\n"
	"    lw = clamp(lw > 0.0 ? lw * 0.8 : lw, -16.0, 5.0);\n"
	"    c *= uExposure * exp2(clamp((lw - log2(uExposure)) * 0.4, -16.0, 5.0));\n"
	"    c = agx(c);\n"
	"    vec2 d = vUv - 0.5;\n"
	"    c = pow(c * (1.0 - dot(d, d) * 0.45), vec3(1.0 / 2.2));\n"
	// A little noise against bands in dark skies.
	"    float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
	"    result = vec4(c + (n - 0.5) / 255.0, 1.0);\n"
	"}\n";

float Step(float a, float b, float x)
{
	const float t = qBound(0.f, (x - a) / (b - a), 1.f);
	return t * t * (3.f - 2.f * t);
}
} // namespace

float ExperimentalExposure(const QVector<float>& luminances, float veilK)
{
	const int bins = 64;
	double h[bins] = { 0 }, total = 0, mean = 0;
	for(float l : luminances)
	{
		const float b = qBound(0.f, (std::log2(qMax(l, 1e-9f)) + 17.f) * 2.f, 63.f);
		const int i = int(b);
		h[i] += 1.f - (b - i);
		h[qMin(i + 1, bins - 1)] += b - i;
	}
	for(int i = 0; i < bins; ++i)
	{
		total += h[i];
		mean += h[i] * std::exp2(i * .5 - 17.);
	}
	if(total <= 0)
		return 1.f;
	const double veil = veilK * mean / total;
	// The middle brightness of the brighter half, without its top tenth.
	const double q0 = .5 * total, q1 = .9 * total;
	double cum = 0, sum = 0;
	for(int i = 0; i < bins; ++i)
	{
		const double o = qMax(qMin(cum + h[i], q1) - qMax(cum, q0), 0.);
		sum += o * std::log2(qMax(std::exp2(i * .5 - 17.), double(kFloor)) + veil);
		cum += h[i];
	}
	const double m = std::exp2(sum / qMax(q1 - q0, 1e-6));
	double e = m > kTarget ? kTarget / m : std::pow(kTarget / m, double(kDark));
	e = qMin(e, kVeilMax / qMax(veil, 1e-9));
	double ev = qBound(double(kEvMin), std::log2(e), double(kEvMax));
	// Not so bright that more than a few pixels wash out.
	double before = 0;
	for(int j = 0; j < bins; ++j)
	{
		const double x = std::exp2(kEvMin + (kEvMax - kEvMin) * j / 63.) / kHiLevel;
		double g = 0;
		for(int i = 0; i < bins; ++i)
		{
			const float b = i * .5f - 17.f;
			const double v = std::pow(x * (std::exp2(double(b)) + veil), 6.);
			g += h[i] * (1.f - Step(0.f, 2.f, b)) * v / (1. + v);
		}
		g /= kHiSurface * total;
		if(g > 1.)
		{
			const double a = j > 0 ? std::log(qMax(before, 1e-20)) : 0., b = std::log(g);
			const double at = qMax(j - 1. + qBound(0., -a / qMax(b - a, 1e-6), 1.), 0.) / 63.;
			ev = qMin(ev, kEvMin + (kEvMax - kEvMin) * at);
			break;
		}
		before = g;
	}
	return float(std::exp2(ev));
}

ExperimentalPost::ExperimentalPost()
{
	std::fill(m_weights, m_weights + 8, 0.f);
}

ExperimentalPost::~ExperimentalPost()
{
	FreeTargets();
	delete m_down;
	delete m_tone;
	delete m_vao;
}

void ExperimentalPost::FreeTargets()
{
	for(QOpenGLFramebufferObject** f : { &m_scene, &m_plain, &m_half, &m_small })
	{
		delete *f;
		*f = 0;
	}
	m_size = QSize();
}

bool ExperimentalPost::Prepare(const QSize& size)
{
	if(m_failed || size.width() < 64 || size.height() < 64)
		return false;
	if(!m_tone)
	{
		m_down = new QOpenGLShaderProgram;
		m_tone = new QOpenGLShaderProgram;
		for(QOpenGLShaderProgram* p : { m_down, m_tone })
		{
			p->addShaderFromSourceCode(QOpenGLShader::Vertex, kFullVertex);
			p->addShaderFromSourceCode(QOpenGLShader::Fragment, p == m_down ? kDownFragment : kToneFragment);
			if(!p->link())
			{
				fprintf(stderr, "3D view, Experimental look: %s\n", qPrintable(p->log().trimmed()));
				m_failed = true;
				return false;
			}
		}
		m_vao = new QOpenGLVertexArrayObject;
		m_vao->create();
	}
	if(size == m_size)
		return true;
	FreeTargets();
	QOpenGLFramebufferObjectFormat format;
	format.setInternalTextureFormat(GL_RGBA16F);
	const QSize half(qMax(1, size.width() / 2), qMax(1, size.height() / 2));
	const QSize sixteenth(qMax(1, size.width() / 16), qMax(1, size.height() / 16));
	m_plain = new QOpenGLFramebufferObject(size, format);
	m_small = new QOpenGLFramebufferObject(sixteenth, format);
	format.setMipmap(true);
	m_half = new QOpenGLFramebufferObject(half, format);
	format.setMipmap(false);
	format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
	format.setSamples(4);
	m_scene = new QOpenGLFramebufferObject(size, format);
	for(QOpenGLFramebufferObject* f : { m_plain, m_small, m_half, m_scene })
		if(!f->isValid())
		{
			fprintf(stderr, "3D view: this driver cannot make the pictures the Experimental look needs.\n");
			FreeTargets();
			m_failed = true;
			return false;
		}
	QOpenGLFunctions* gl = QOpenGLContext::currentContext()->functions();
	for(QOpenGLFramebufferObject* f : { m_plain, m_half })
	{
		gl->glBindTexture(GL_TEXTURE_2D, f->texture());
		gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f == m_half ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR);
		gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	gl->glBindTexture(GL_TEXTURE_2D, 0);
	// The bloom's sizes go by the picture's height (AuExpPost::SetupUniforms).
	const float h = float(size.height());
	float sum = 0.f, veil = 0.f;
	for(int k = 0; k < 8; ++k)
	{
		const float x = qBound(0.f, k + std::log2(900.f / h), 7.f);
		const int i = qMin(int(x), 6);
		m_weights[k] = (qMin(half.width(), half.height()) >> k) > 2 ? kWeight[i] + (kWeight[i + 1] - kWeight[i]) * (x - i) : 0.f;
		const float r = qBound(0.f, (1.2f * (2 << k) / h - .1f) / .5f, 1.f);
		sum += m_weights[k];
		veil += m_weights[k] * 5.6f * r * r * (3.f - 2.f * r);
	}
	m_veil = kBloomMix * veil / qMax(1e-6f, sum);
	m_size = size;
	return true;
}

void ExperimentalPost::Pass(QOpenGLShaderProgram* program, QOpenGLFramebufferObject* source, unsigned int target, const QSize& size)
{
	QOpenGLFunctions* gl = QOpenGLContext::currentContext()->functions();
	gl->glBindFramebuffer(GL_FRAMEBUFFER, target);
	gl->glViewport(0, 0, size.width(), size.height());
	gl->glActiveTexture(GL_TEXTURE0);
	gl->glBindTexture(GL_TEXTURE_2D, source->texture());
	program->setUniformValue("uSource", 0);
	m_vao->bind();
	gl->glDrawArrays(GL_TRIANGLES, 0, 3);
	m_vao->release();
}

bool ExperimentalPost::Paint(unsigned int target, const QSize& size, const std::function<void(float)>& draw)
{
	QOpenGLFunctions* gl = QOpenGLContext::currentContext()->functions();
	if(!Prepare(size))
	{
		gl->glBindFramebuffer(GL_FRAMEBUFFER, target);
		return false;
	}
	// What glows is held back by the exposure, and the exposure is measured
	// on the picture: drawn again while it still moves (rarely more than once
	// when the view turns).
	QVector<float> pixels, light;
	for(int round = 0; round < 5; ++round)
	{
		m_scene->bind();
		gl->glViewport(0, 0, size.width(), size.height());
		gl->glEnable(GL_DEPTH_TEST);
		gl->glDisable(GL_BLEND);
		gl->glDepthMask(true);
		gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		draw(qMin(1.f, std::pow(m_exposure, -1.f / 2.2f)));
		QOpenGLFramebufferObject::blitFramebuffer(m_plain, m_scene);
		gl->glDisable(GL_DEPTH_TEST);
		gl->glDisable(GL_BLEND);
		gl->glDisable(GL_CULL_FACE);
		m_down->bind();
		Pass(m_down, m_plain, m_half->handle(), m_half->size());
		m_down->release();
		gl->glBindTexture(GL_TEXTURE_2D, m_half->texture());
		gl->glGenerateMipmap(GL_TEXTURE_2D);

		QOpenGLFramebufferObject::blitFramebuffer(m_small, QRect(QPoint(0, 0), m_small->size()), m_half,
				QRect(QPoint(0, 0), m_half->size()), GL_COLOR_BUFFER_BIT, GL_LINEAR);
		m_small->bind();
		const int count = m_small->width() * m_small->height();
		pixels.resize(count * 4);
		light.resize(count);
		gl->glReadPixels(0, 0, m_small->width(), m_small->height(), GL_RGBA, GL_FLOAT, pixels.data());
		for(int i = 0; i < count; ++i)
			light[i] = pixels[i * 4] * .2126f + pixels[i * 4 + 1] * .7152f + pixels[i * 4 + 2] * .0722f;
		const float was = m_exposure;
		m_exposure = ExperimentalExposure(light, m_veil);
		if(std::fabs(std::log2(m_exposure / was)) < .05f)
			break;
	}
	m_tone->bind();
	gl->glActiveTexture(GL_TEXTURE1);
	gl->glBindTexture(GL_TEXTURE_2D, m_half->texture());
	m_tone->setUniformValue("uHalf", 1);
	m_tone->setUniformValueArray("uWeights", m_weights, 8, 1);
	int levels = 0;
	while(levels < 8 && m_weights[levels] > 0.f)
		++levels;
	m_tone->setUniformValue("uLevels", levels);
	m_tone->setUniformValue("uExposure", m_exposure);
	Pass(m_tone, m_plain, target, size);
	m_tone->release();
	gl->glActiveTexture(GL_TEXTURE1);
	gl->glBindTexture(GL_TEXTURE_2D, 0);
	gl->glActiveTexture(GL_TEXTURE0);
	gl->glBindTexture(GL_TEXTURE_2D, 0);
	gl->glEnable(GL_DEPTH_TEST);
	return true;
}
