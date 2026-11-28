#include "Viewport3D.h"
#include "GameTextures.h"
#include <QKeySequence>
#include "TextureLoader.h"

#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QMap>
#include <QFont>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QOpenGLContext>
#include <QPen>
#include <QMouseEvent>
#include <QPainter>
#include <QOpenGLContext>
#include <QOpenGLShader>
#include <QSurfaceFormat>
#include <QVector2D>
#include <QVector3D>
#include <QDebug>
#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <utility>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cmath>
#include <limits>
#include <numbers>

namespace nbeditor {
namespace {

QFont viewportFont(const QString &family, int pointSize, QFont::Weight weight = QFont::Normal)
{
    return QFont(family, pointSize, weight);
}

QColor linkColor(const QString &section)
{
    if (section == QStringLiteral("shocks") || section == QStringLiteral("shocks2") || section == QStringLiteral("shocks3")) {
        return QColor(255, 140, 64);
    }
    if (section == QStringLiteral("hydros")) {
        return QColor(65, 190, 255);
    }
    if (section == QStringLiteral("exhausts")) {
        return QColor(255, 130, 75);
    }
    if (section == QStringLiteral("ropes")) {
        return QColor(255, 204, 60);
    }
    if (section == QStringLiteral("ties")) {
        return QColor(205, 112, 255);
    }
    if (section == QStringLiteral("commands") || section == QStringLiteral("commands2")) {
        return QColor(255, 86, 153);
    }
    if (section == QStringLiteral("rotators") || section == QStringLiteral("rotators2")) {
        return QColor(75, 232, 143);
    }
    if (section == QStringLiteral("animators")) {
        return QColor(130, 220, 120);
    }
    if (section == QStringLiteral("wings")) {
        return QColor(179, 132, 255);
    }
    if (section == QStringLiteral("slidenodes")) {
        return QColor(180, 215, 100);
    }
    return QColor(197, 207, 225);
}

double dot(const Vec3 &a, const Vec3 &b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 subtract(const Vec3 &a, const Vec3 &b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 add(const Vec3 &a, const Vec3 &b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 scale(const Vec3 &a, double factor)
{
    return {a.x * factor, a.y * factor, a.z * factor};
}

Vec3 cross(const Vec3 &a, const Vec3 &b)
{
    return {a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}

Vec3 normalized(const Vec3 &value)
{
    const double length = std::sqrt(dot(value, value));
    if (length < 1.0e-9) return {};
    return scale(value, 1.0 / length);
}

Vec3 rotateEulerDegrees(Vec3 value, double xDegrees, double yDegrees, double zDegrees)
{
    const double x = qDegreesToRadians(xDegrees);
    const double y = qDegreesToRadians(yDegrees);
    const double z = qDegreesToRadians(zDegrees);

    const double cy = std::cos(x);
    const double sy = std::sin(x);
    value = {value.x, value.y * cy - value.z * sy, value.y * sy + value.z * cy};

    const double cy2 = std::cos(y);
    const double sy2 = std::sin(y);
    value = {value.x * cy2 + value.z * sy2, value.y, -value.x * sy2 + value.z * cy2};

    const double cz = std::cos(z);
    const double sz = std::sin(z);
    value = {value.x * cz - value.y * sz, value.x * sz + value.y * cz, value.z};
    return value;
}

const QPointF *findCabUv(const CabSubmesh &submesh, const QString &nodeId)
{
    // RoR FlexObj::ComputeVertexPos() searches the active submesh's ordered
    // texcoords range and returns the first matching node entry. Duplicate node
    // IDs are legal in real truck files, so the index keeps only the first row.
    if (submesh.indexedRowCount != submesh.texcoords.size()) {
        submesh.firstRowByLowerId.clear();
        for (qsizetype row = 0; row < submesh.texcoords.size(); ++row) {
            const QString key = submesh.texcoords.at(row).nodeId.toLower();
            if (!submesh.firstRowByLowerId.contains(key)) submesh.firstRowByLowerId.insert(key, row);
        }
        submesh.indexedRowCount = submesh.texcoords.size();
    }
    const auto it = submesh.firstRowByLowerId.constFind(nodeId.toLower());
    if (it == submesh.firstRowByLowerId.cend()) return nullptr;
    return &submesh.texcoords.at(it.value()).uv;
}

bool textureTransformForTriangle(const QPolygonF &screenTriangle,
                                 const QPointF &uv0, const QPointF &uv1, const QPointF &uv2,
                                 const QSize &textureSize, QTransform *transform,
                                 bool vOriginAtTop = false)
{
    if (screenTriangle.size() != 3 || !transform || textureSize.isEmpty()) return false;
    const auto toSource = [&textureSize, vOriginAtTop](const QPointF &uv) {
        const double sourceY = vOriginAtTop ? uv.y() : (1.0 - uv.y());
        return QPointF(uv.x() * textureSize.width(), sourceY * textureSize.height());
    };
    const QPointF s0 = toSource(uv0);
    const QPointF s1 = toSource(uv1);
    const QPointF s2 = toSource(uv2);
    QPolygonF source;
    source << s0 << s1 << s2 << (s1 + s2 - s0);
    QPolygonF target;
    const QPointF p0 = screenTriangle[0];
    const QPointF p1 = screenTriangle[1];
    const QPointF p2 = screenTriangle[2];
    target << p0 << p1 << p2 << (p1 + p2 - p0);
    return QTransform::quadToQuad(source, target, *transform);
}

void drawTexturedTriangle(QPainter &painter, const QImage &texture,
                          const QPointF &p0, const QPointF &p1, const QPointF &p2,
                          const QPointF &uv0, const QPointF &uv1, const QPointF &uv2,
                          double opacity = 1.0, bool vOriginAtTop = false)
{
    if (texture.isNull()) return;
    QPolygonF triangle;
    triangle << p0 << p1 << p2;
    QTransform textureTransform;
    if (!textureTransformForTriangle(triangle, uv0, uv1, uv2, texture.size(), &textureTransform, vOriginAtTop)) return;
    QPainterPath clip;
    clip.addPolygon(triangle);
    clip.closeSubpath();
    painter.save();
    painter.setClipPath(clip);
    painter.setOpacity(std::clamp(opacity, 0.0, 1.0));
    painter.setTransform(textureTransform, true);
    painter.drawImage(QPointF(0.0, 0.0), texture);
    painter.restore();
}

double niceGridStep(double span)
{
    const double target = std::max(span / 16.0, 0.1);
    const double power = std::pow(10.0, std::floor(std::log10(target)));
    const double fraction = target / power;
    if (fraction <= 1.0) return power;
    if (fraction <= 2.0) return 2.0 * power;
    if (fraction <= 5.0) return 5.0 * power;
    return 10.0 * power;
}

} // namespace

Viewport3D::Viewport3D(QWidget *parent)
    : QOpenGLWidget(parent)
{
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(2, 1);
    format.setProfile(QSurfaceFormat::NoProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    setFormat(format);
    setMinimumSize(500, 400);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAutoFillBackground(false);
}

Viewport3D::~Viewport3D()
{
    shutdownMeshLoader();
}

void Viewport3D::shutdownMeshLoader()
{
    // Stop scheduling more assets before cancelling the active import task. This
    // is called from MainWindow::closeEvent as well as the destructor so no
    // in-process QtConcurrent task can outlive the viewport.
    shuttingDown_ = true;
    ++meshLoadGeneration_;
    pendingMeshAssetPaths_.clear();
    pendingMeshAssetIndex_ = 0;
    if (meshLoadCancelFlag_) {
        meshLoadCancelFlag_->store(true, std::memory_order_relaxed);
    }

    if (meshLoadWatcher_) {
        QFutureWatcher<MeshGeometry> *watcher = meshLoadWatcher_;
        QFuture<MeshGeometry> future = watcher->future();
        if (future.isRunning()) future.waitForFinished();
        disconnect(watcher, nullptr, this, nullptr);
        meshLoadWatcher_ = nullptr;
        delete watcher;
    }
    meshLoadCancelFlag_.reset();
}

void Viewport3D::initializeGL()
{
    glFunctions_ = context() ? context()->functions() : nullptr;
    gpuMeshBuffersDirty_ = true;
    gpuTextureCacheDirty_ = true;
    gpuTextureIds_.clear();
    gpuPipelineReady_ = initializeGpuPipeline();
    qDebug().noquote() << QStringLiteral("[NB Editor][viewport] DPR=%1 logical=%2x%3 physical=%4x%5 textHinting=Qt-default unpackAlignmentRestored=true")
        .arg(devicePixelRatioF(), 0, 'f', 3).arg(width()).arg(height())
        .arg(qRound(width() * devicePixelRatioF())).arg(qRound(height() * devicePixelRatioF()));
    if (glFunctions_) {
        glFunctions_->glClearColor(15.0f / 255.0f, 18.0f / 255.0f, 25.0f / 255.0f, 1.0f);
        glFunctions_->glEnable(GL_BLEND);
        glFunctions_->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glFunctions_->glEnable(GL_DEPTH_TEST);
        glFunctions_->glDepthFunc(GL_LEQUAL);
        glFunctions_->glDisable(GL_CULL_FACE);
    }
}

bool Viewport3D::initializeGpuPipeline()
{
    if (!glFunctions_) return false;

    static const char *vertexShader = R"GLSL(
#version 120
attribute vec3 aPosition;
attribute vec2 aUv;
attribute vec4 aColor;
varying vec2 vUv;
varying vec4 vColor;
uniform vec3 uTarget;
uniform vec3 uRight;
uniform vec3 uUp;
uniform vec3 uToCamera;
uniform float uDistance;
uniform float uFocal;
uniform vec2 uViewport;
uniform float uNear;
uniform float uFar;
uniform int uOrtho;
uniform float uOrthoRange;
void main()
{
    vec3 relative = aPosition - uTarget;
    float along = dot(relative, uToCamera);
    float cameraDepth = uDistance - along;
    float x = dot(relative, uRight);
    float y = dot(relative, uUp);
    if (uOrtho != 0) {
        // Orthographic: same on-screen scale as the perspective view at the target.
        float s = uFocal / uDistance;
        gl_Position = vec4(2.0 * x * s / uViewport.x, 2.0 * y * s / uViewport.y, -along / uOrthoRange, 1.0);
    } else {
        // The real (possibly negative) camera depth goes into w, so OpenGL clips
        // triangles that cross the camera plane correctly instead of smearing them.
        float a = (uFar + uNear) / (uFar - uNear);
        float b = (-2.0 * uFar * uNear) / (uFar - uNear);
        gl_Position = vec4(2.0 * x * uFocal / uViewport.x, 2.0 * y * uFocal / uViewport.y,
                           a * cameraDepth + b, cameraDepth);
    }
    vUv = aUv;
    vColor = aColor;
}
)GLSL";

    static const char *fragmentShader = R"GLSL(
#version 120
varying vec2 vUv;
varying vec4 vColor;
uniform sampler2D uTexture;
uniform int uUseTexture;
uniform int uForceBlack;
// How texture alpha is used: 0 ignored, 1 blended, 2 cut out at uAlphaCutoff,
// 3 opaque texels only, 4 translucent texels only (3 and 4 together draw a
// texture that mixes solid and see-through parts without sorting artifacts).
uniform int uAlphaMode;
uniform float uAlphaCutoff;
uniform int uMirror;
uniform float uOpacity;
uniform float uBackShade;
void main()
{
    vec4 color = vColor;
    if (uForceBlack != 0) {
        color = vec4(0.0, 0.0, 0.0, 1.0);
    } else if (uMirror != 0) {
        // RoR swaps a videocamera material's texture for a live camera image.
        // The viewer has no camera feed, so show a neutral sky/ground gradient
        // instead of the flat grey placeholder texture.
        color = vec4(mix(vec3(0.62, 0.74, 0.90), vec3(0.30, 0.33, 0.30), clamp(vUv.y, 0.0, 1.0)), 1.0);
    } else if (uUseTexture != 0) {
        vec4 texel = texture2D(uTexture, vUv);
        if (uAlphaMode == 0) {
            // RoR only blends the *_transparent material types. For every other
            // type the alpha channel carries unrelated data (specular, masks).
            texel.a = 1.0;
        } else if (uAlphaMode == 2) {
            if (texel.a < uAlphaCutoff) discard;
            texel.a = 1.0;
        } else if (uAlphaMode == 3) {
            if (texel.a < 0.97) discard;
            texel.a = 1.0;
        } else if (uAlphaMode == 4) {
            if (texel.a >= 0.97) discard;
        }
        color *= texel;
    }
    color.a *= uOpacity;
    if (color.a < 0.015) discard;
    // Back faces of a two sided surface are shaded darker so they can be told apart.
    if (uBackShade < 0.999 && !gl_FrontFacing) color.rgb *= uBackShade;
    gl_FragColor = color;
}
)GLSL";

    if (!gpuProgram_.addShaderFromSourceCode(QOpenGLShader::Vertex, vertexShader)) {
        qWarning().noquote() << "GPU vertex shader compilation failed:" << gpuProgram_.log();
        return false;
    }
    if (!gpuProgram_.addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentShader)) {
        qWarning().noquote() << "GPU fragment shader compilation failed:" << gpuProgram_.log();
        return false;
    }
    gpuProgram_.bindAttributeLocation("aPosition", 0);
    gpuProgram_.bindAttributeLocation("aUv", 1);
    gpuProgram_.bindAttributeLocation("aColor", 2);
    if (!gpuProgram_.link()) {
        qWarning().noquote() << "GPU shader linking failed:" << gpuProgram_.log();
        return false;
    }

    if (!gpuBeamVertexBuffer_.create()) {
        qWarning() << "Could not create the beam GPU buffer; using the CPU fallback renderer.";
        return false;
    }
    qDebug().noquote() << QStringLiteral("[NB Editor][GPU] OpenGL renderer=\"%1\" version=\"%2\" vendor=\"%3\"")
        .arg(QString::fromLatin1(reinterpret_cast<const char *>(glFunctions_->glGetString(GL_RENDERER))),
             QString::fromLatin1(reinterpret_cast<const char *>(glFunctions_->glGetString(GL_VERSION))),
             QString::fromLatin1(reinterpret_cast<const char *>(glFunctions_->glGetString(GL_VENDOR))));
    qDebug() << "[NB Editor][GPU] Depth-tested mesh/wheel/cab-triangle rendering enabled.";
    return true;
}

void Viewport3D::setGpuCameraUniforms()
{
    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const QVector3D target(static_cast<float>(target_.x), static_cast<float>(target_.y), static_cast<float>(target_.z));
    const QVector3D right(static_cast<float>(std::cos(yaw)), 0.0f, static_cast<float>(-std::sin(yaw)));
    const QVector3D up(static_cast<float>(-std::sin(pitch) * std::sin(yaw)),
                       static_cast<float>(std::cos(pitch)),
                       static_cast<float>(-std::sin(pitch) * std::cos(yaw)));
    const QVector3D toCamera(static_cast<float>(std::cos(pitch) * std::sin(yaw)),
                             static_cast<float>(std::sin(pitch)),
                             static_cast<float>(std::cos(pitch) * std::cos(yaw)));
    const float nearZ = static_cast<float>(nearPlane());
    const float farPlane = static_cast<float>(std::max(distance_ * 12.0, 250.0));
    gpuProgram_.setUniformValue("uTarget", target);
    gpuProgram_.setUniformValue("uRight", right);
    gpuProgram_.setUniformValue("uUp", up);
    gpuProgram_.setUniformValue("uToCamera", toCamera);
    gpuProgram_.setUniformValue("uDistance", static_cast<float>(distance_));
    gpuProgram_.setUniformValue("uFocal", static_cast<float>(std::max(1, height()) * 0.92));
    gpuProgram_.setUniformValue("uViewport", QVector2D(static_cast<float>(std::max(1, width())),
                                                        static_cast<float>(std::max(1, height()))));
    gpuProgram_.setUniformValue("uNear", nearZ);
    gpuProgram_.setUniformValue("uFar", farPlane);
    gpuProgram_.setUniformValue("uOrtho", orthographic_ ? 1 : 0);
    gpuProgram_.setUniformValue("uOrthoRange", static_cast<float>(std::max(distance_ * 20.0, 500.0)));
    gpuProgram_.setUniformValue("uBackShade", 1.0f);
}

void Viewport3D::configureGpuVertexAttributes()
{
    if (!glFunctions_) return;
    glFunctions_->glEnableVertexAttribArray(0);
    glFunctions_->glEnableVertexAttribArray(1);
    glFunctions_->glEnableVertexAttribArray(2);
    glFunctions_->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GpuVertex),
                                        reinterpret_cast<const void *>(offsetof(GpuVertex, x)));
    glFunctions_->glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GpuVertex),
                                        reinterpret_cast<const void *>(offsetof(GpuVertex, u)));
    glFunctions_->glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(GpuVertex),
                                        reinterpret_cast<const void *>(offsetof(GpuVertex, r)));
}

unsigned int Viewport3D::uploadGpuTexture(const QString &path, bool flipVertical)
{
    if (path.isEmpty() || !glFunctions_) return 0;
    const QString cacheKey = path + QChar(0x1f) + (flipVertical ? QStringLiteral("flip-v") : QStringLiteral("keep-v"));
    if (gpuTextureIds_.contains(cacheKey)) return gpuTextureIds_.value(cacheKey);

    if (!textureCache_.contains(path)) textureCache_.insert(path, loadTextureImageCached(path));
    const QImage image = textureCache_.value(path);
    if (image.isNull()) {
        qWarning().noquote() << QStringLiteral("[NB Editor][GPU texture] SKIP path=\"%1\" reason=decoder returned an empty image")
            .arg(path);
        gpuTextureIds_.insert(cacheKey, 0);
        return 0;
    }

    QImage glImage = image.convertToFormat(QImage::Format_RGBA8888);
    if (flipVertical) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        glImage = glImage.flipped(Qt::Vertical);
#else
        glImage = glImage.mirrored(false, true);
#endif
    }
    GLuint textureId = 0;
    glFunctions_->glGenTextures(1, &textureId);
    if (textureId == 0) {
        gpuTextureIds_.insert(cacheKey, 0);
        return 0;
    }
    GLint previousActiveTexture = GL_TEXTURE0;
    GLint previousTextureBinding = 0;
    GLint previousUnpackAlignment = 4;
    glFunctions_->glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glFunctions_->glActiveTexture(GL_TEXTURE0);
    glFunctions_->glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTextureBinding);
    glFunctions_->glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousUnpackAlignment);

    glFunctions_->glBindTexture(GL_TEXTURE_2D, textureId);
    glFunctions_->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glFunctions_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glFunctions_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFunctions_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glFunctions_->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    // Anisotropic filtering keeps atlas textures sharp on surfaces seen at a
    // grazing angle (bumpers, roof racks, door sills).
    if (QOpenGLContext *context = QOpenGLContext::currentContext();
        context && context->hasExtension(QByteArrayLiteral("GL_EXT_texture_filter_anisotropic"))) {
        GLfloat maxAnisotropy = 1.0f;
        glFunctions_->glGetFloatv(0x84FF, &maxAnisotropy); // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
        if (maxAnisotropy > 1.0f) {
            glFunctions_->glTexParameterf(GL_TEXTURE_2D, 0x84FE, std::min(maxAnisotropy, 8.0f)); // GL_TEXTURE_MAX_ANISOTROPY_EXT
        }
    }
    while (glFunctions_->glGetError() != GL_NO_ERROR) {}
    glFunctions_->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, glImage.width(), glImage.height(), 0,
                               GL_RGBA, GL_UNSIGNED_BYTE, glImage.constBits());
    const GLenum uploadError = glFunctions_->glGetError();

    // GL_UNPACK_ALIGNMENT is shared context state. Leaving it at 1 can corrupt
    // Qt's later uploads of glyph-atlas textures used by QPainter on GL widgets.
    glFunctions_->glPixelStorei(GL_UNPACK_ALIGNMENT, previousUnpackAlignment);
    glFunctions_->glGenerateMipmap(GL_TEXTURE_2D);
    const GLenum mipmapError = glFunctions_->glGetError();
    glFunctions_->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTextureBinding));
    glFunctions_->glActiveTexture(static_cast<GLenum>(previousActiveTexture));
    if (uploadError != GL_NO_ERROR || mipmapError != GL_NO_ERROR) {
        qWarning().noquote() << QStringLiteral("[NB Editor][GPU texture] FAIL path=\"%1\" id=%2 uploadGL=0x%3 mipmapGL=0x%4")
            .arg(path).arg(textureId).arg(static_cast<unsigned int>(uploadError), 0, 16)
            .arg(static_cast<unsigned int>(mipmapError), 0, 16);
        glFunctions_->glDeleteTextures(1, &textureId);
        gpuTextureIds_.insert(cacheKey, 0);
        return 0;
    }
    qDebug().noquote() << QStringLiteral("[NB Editor][GPU texture] OK path=\"%1\" id=%2 size=%3x%4 unpackAlignmentRestored=%5")
        .arg(path).arg(textureId).arg(glImage.width()).arg(glImage.height()).arg(previousUnpackAlignment);
    gpuTextureIds_.insert(cacheKey, textureId);
    return textureId;
}

void Viewport3D::setDocument(TruckDocument *document, bool fit)
{
    const QString nextSourcePath = document ? QFileInfo(document->sourcePath).absoluteFilePath() : QString();
    if (nextSourcePath != resolvedSourcePath_) {
        gpuTextureCacheDirty_ = true;
        resolvedSourcePath_ = nextSourcePath;
        assetResolutionCache_.clear();
        recursiveAssetIndex_.clear();
        recursiveAssetIndexBuilt_ = false;
    }
    QString nextMaterialSignature;
    if (document) {
        QStringList materialNames = document->managedMaterialTextures.keys();
        std::sort(materialNames.begin(), materialNames.end());
        for (const QString &name : materialNames) {
            nextMaterialSignature += name + QLatin1Char('=')
                + document->managedMaterialTextures.value(name) + QLatin1Char('\n');
        }
    }
    if (nextMaterialSignature != managedMaterialTextureSignature_) {
        gpuTextureCacheDirty_ = true;
        managedMaterialTextureSignature_ = nextMaterialSignature;
        textureCache_.clear();
        document_ = document;
        // Imported geometry does not depend on the material table; only the
        // material -> texture bindings do. Re-bind instead of re-importing.
        refreshCachedMeshMaterials();
    }
    document_ = document;
    gpuMeshBuffersDirty_ = true;
    meshWorldPositionCache_.clear();
    resolveMeshAssets();
    if (!document_) {
        clearSelection();
    } else {
        for (int i = selectedNodeIds_.size() - 1; i >= 0; --i) {
            if (!document_->findNode(selectedNodeIds_.at(i))) selectedNodeIds_.removeAt(i);
        }
        if (!document_->findNode(activeNode_)) {
            activeNode_ = selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last();
        }
    }

    selectedBeamIdentityFound_ = false;
    if (document_ && !selectedBeamNodeA_.isEmpty() && !selectedBeamNodeB_.isEmpty()) {
        for (const Link &beam : document_->links) {
            const bool sameDirection = beam.nodeA == selectedBeamNodeA_ && beam.nodeB == selectedBeamNodeB_;
            const bool reverseDirection = beam.nodeA == selectedBeamNodeB_ && beam.nodeB == selectedBeamNodeA_;
            if (beam.section == selectedBeamSection_ && (sameDirection || reverseDirection)) {
                selectedBeamIdentityFound_ = true;
                break;
            }
        }
    }
    if (fit) {
        fitCamera();
    } else {
        update();
    }
}

void Viewport3D::setShowNodes(bool enabled)
{
    showNodes_ = enabled;
    update();
}

void Viewport3D::setShowBeams(bool enabled)
{
    showBeams_ = enabled;
    update();
}

void Viewport3D::setShowLabels(bool enabled)
{
    showLabels_ = enabled;
    update();
}

void Viewport3D::setShowMeshes(bool enabled)
{
    showMeshes_ = enabled;
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setShowMeshLabels(bool enabled)
{
    showMeshLabels_ = enabled;
    update();
}

void Viewport3D::setShowAttachments(bool enabled)
{
    showAttachments_ = enabled;
    update();
}

void Viewport3D::setShowInvisible(bool enabled)
{
    showInvisible_ = enabled;
    update();
}

void Viewport3D::setShowWheels(bool enabled)
{
    showWheels_ = enabled;
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setShowCabTriangles(bool enabled)
{
    showCabTriangles_ = enabled;
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setShowSubmeshTextures(bool enabled)
{
    showSubmeshTextures_ = enabled;
    gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setLinkFilter(const QString &section)
{
    linkFilter_ = section;
    update();
}

void Viewport3D::setMeshSearchPaths(const QStringList &paths)
{
    gpuTextureCacheDirty_ = true;
    gpuMeshBuffersDirty_ = true;
    QStringList cleaned;
    for (const QString &path : paths) {
        const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        if (QFileInfo(absolute).isDir() && !cleaned.contains(absolute)) cleaned.push_back(absolute);
    }
    meshSearchPaths_ = cleaned;
    assetResolutionCache_.clear();
    recursiveAssetIndex_.clear();
    recursiveAssetIndexBuilt_ = false;
    meshResolvedPaths_.clear();
    meshResolvedMaterialTextures_.clear();
    wheelMaterialTextures_.clear();
    wheelFaceTextures_.clear();
    meshLoadErrors_.clear();
    meshWorldPositionCache_.clear();
    textureCache_.clear();
    clearTextureImageCache();
    // Already imported meshes stay cached (their files did not change); only
    // texture bindings are refreshed, so adding a folder no longer re-imports
    // every mesh of the vehicle.
    refreshCachedMeshMaterials();
    resolveMeshAssets();
    update();
}

QStringList Viewport3D::meshSearchPaths() const
{
    return meshSearchPaths_;
}

void Viewport3D::setGlobalMeshOpacity(int opacity)
{
    const int next = std::clamp(opacity, 0, 100);
    // Opacity is applied while drawing. The GPU buffers only depend on it through
    // the "is any mesh visible" test that hides procedural wheels, which flips
    // when the value crosses zero.
    const bool crossesZero = (globalMeshOpacity_ <= 0) != (next <= 0);
    globalMeshOpacity_ = next;
    if (crossesZero) gpuMeshBuffersDirty_ = true;
    update();
}

int Viewport3D::globalMeshOpacity() const
{
    return globalMeshOpacity_;
}

void Viewport3D::setMeshVisible(const QString &id, bool visible)
{
    const bool previous = meshVisibility_.value(id, true);
    meshVisibility_.insert(id, visible);
    if (previous != visible && isWheelMeshInstance(id)) gpuMeshBuffersDirty_ = true;
    update();
}

void Viewport3D::setMeshOpacity(const QString &id, int opacity)
{
    const int next = std::clamp(opacity, 0, 100);
    const int previous = meshOpacity_.value(id, 100);
    meshOpacity_.insert(id, next);
    if ((previous <= 0) != (next <= 0) && isWheelMeshInstance(id)) gpuMeshBuffersDirty_ = true;
    update();
}

bool Viewport3D::isWheelMeshInstance(const QString &id) const
{
    if (!document_) return false;
    for (const MeshInstance &instance : document_->meshes) {
        if (instance.id == id) return instance.wheelMesh;
    }
    return false;
}

void Viewport3D::refreshCachedMeshMaterials()
{
    if (!document_) return;
    for (auto it = meshGeometryCache_.begin(); it != meshGeometryCache_.end();) {
        if (!it->loaded) {
            // Failed imports are retried: the missing converter, asset or search
            // path may have changed.
            it = meshGeometryCache_.erase(it);
            continue;
        }
        for (MeshMaterial &material : it->materials) {
            // Keep the previous binding when nothing new resolves: a texture found
            // by the importer's name-based fallback has no material entry to match.
            const QString resolved = MeshAssetLoader::resolveMaterialTexture(
                material.name, it.key(), meshSearchPaths_, document_->managedMaterialTextures);
            if (!resolved.isEmpty()) material.texturePath = resolved;
        }
        ++it;
    }
}

QVector<MeshDisplayInfo> Viewport3D::meshDisplayItems() const
{
    QVector<MeshDisplayInfo> items;
    if (!document_) return items;
    items.reserve(document_->meshes.size());
    for (const MeshInstance &instance : document_->meshes) {
        MeshDisplayInfo item;
        item.id = instance.id;
        item.section = instance.section;
        item.assetName = instance.assetName;
        item.resolvedPath = meshResolvedPaths_.value(instance.id);
        item.visible = meshVisibility_.value(instance.id, true);
        item.opacity = meshOpacity_.value(instance.id, 100);
        item.loaded = !item.resolvedPath.isEmpty()
            && meshGeometryCache_.contains(item.resolvedPath)
            && meshGeometryCache_.value(item.resolvedPath).loaded
            && meshTransformError(instance).isEmpty();
        if (item.loaded) {
            item.status = QStringLiteral("Loaded · %1 triangles").arg(meshGeometryCache_.value(item.resolvedPath).faces.size());
        } else if (!meshLoadErrors_.value(instance.id).isEmpty()) {
            item.status = meshLoadErrors_.value(instance.id);
        } else if (!item.resolvedPath.isEmpty() && !meshGeometryCache_.contains(item.resolvedPath)) {
            // A path has already resolved and the unique asset is in the import
            // queue (or currently being imported). Do not report this as missing.
            item.status = QStringLiteral("Loading…");
        } else if (!item.resolvedPath.isEmpty() && meshGeometryCache_.contains(item.resolvedPath)
                   && !meshGeometryCache_.value(item.resolvedPath).loaded) {
            item.status = QStringLiteral("Import failed: %1").arg(meshGeometryCache_.value(item.resolvedPath).error);
        } else if (!item.resolvedPath.isEmpty()) {
            item.status = QStringLiteral("Not ready");
        } else {
            item.status = QStringLiteral("Asset not found in search paths");
        }
        items.push_back(item);
    }
    return items;
}

QString Viewport3D::findMeshAsset(const QString &assetName) const
{
    const QString normalizedName = assetName.trimmed().replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (normalizedName.isEmpty()) return {};
    const QFileInfo namedInfo(normalizedName);
    if (namedInfo.isAbsolute() && namedInfo.isFile()) return namedInfo.absoluteFilePath();

    QStringList candidates;
    QStringList roots;
    if (document_ && !document_->sourcePath.isEmpty()) {
        const QString sourceRoot = QFileInfo(document_->sourcePath).absolutePath();
        roots.push_back(sourceRoot);
        candidates << QDir(sourceRoot).filePath(normalizedName)
                   << QDir(sourceRoot).filePath(QStringLiteral("meshes/") + normalizedName)
                   << QDir(sourceRoot).filePath(QStringLiteral("models/") + normalizedName);
    }
    roots.append(meshSearchPaths_);
    const QString home = QDir::homePath();
    roots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
          << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
          << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
          << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
          << QStringLiteral("/usr/share/rigsofrods");

    const QString baseName = QFileInfo(normalizedName).fileName();
    for (const QString &root : roots) {
        if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
        candidates << QDir(root).filePath(normalizedName)
                   << QDir(root).filePath(QStringLiteral("meshes/") + normalizedName)
                   << QDir(root).filePath(QStringLiteral("models/") + normalizedName);
    }
    for (QString candidate : candidates) {
        candidate = QDir::cleanPath(candidate);
        if (QFileInfo(candidate).isFile()) return QFileInfo(candidate).absoluteFilePath();
        if (QFileInfo(candidate + QStringLiteral(".xml")).isFile()) return QFileInfo(candidate + QStringLiteral(".xml")).absoluteFilePath();
    }

    if (!recursiveAssetIndexBuilt_) {
        QStringList visitedRoots;
        const QStringList filters = {QStringLiteral("*.mesh"), QStringLiteral("*.mesh.xml"),
                                     QStringLiteral("*.obj"), QStringLiteral("*.dae"),
                                     QStringLiteral("*.gltf"), QStringLiteral("*.glb"),
                                     QStringLiteral("*.3ds"), QStringLiteral("*.fbx")};
        for (const QString &root : roots) {
            const QString absoluteRoot = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
            if (visitedRoots.contains(absoluteRoot) || !QFileInfo(absoluteRoot).isDir()) continue;
            visitedRoots.push_back(absoluteRoot);
            QDirIterator iterator(absoluteRoot, filters, QDir::Files | QDir::NoSymLinks,
                                  QDirIterator::Subdirectories);
            while (iterator.hasNext()) {
                const QString path = iterator.next();
                const QString key = QFileInfo(path).fileName().toLower();
                if (!recursiveAssetIndex_.contains(key)) {
                    recursiveAssetIndex_.insert(key, QFileInfo(path).absoluteFilePath());
                }
            }
        }
        recursiveAssetIndexBuilt_ = true;
    }

    QString indexedPath = recursiveAssetIndex_.value(baseName.toLower());
    if (indexedPath.isEmpty()) indexedPath = recursiveAssetIndex_.value((baseName + QStringLiteral(".xml")).toLower());
    return indexedPath;
}

void Viewport3D::resolveMeshAssets()
{
    if (shuttingDown_) return;

    // Superseded work should not hold up opening another truck. The worker
    // checks this flag while scanning resources and while running converters.
    if (meshLoadCancelFlag_) meshLoadCancelFlag_->store(true, std::memory_order_relaxed);
    meshResolvedPaths_.clear();
    meshResolvedMaterialTextures_.clear();
    wheelMaterialTextures_.clear();
    wheelFaceTextures_.clear();
    meshLoadErrors_.clear();
    pendingMeshAssetPaths_.clear();
    pendingMeshAssetIndex_ = 0;
    meshAssetsSinceGpuRebuild_ = 0;
    initialMeshBatchBuilt_ = false;
    meshRebuildTimer_.invalidate();
    ++meshLoadGeneration_;
    submeshTexturePath_.clear();
    if (!document_) return;

    QStringList effectiveRoots;
    if (!document_->sourcePath.isEmpty()) effectiveRoots << QFileInfo(document_->sourcePath).absolutePath();
    effectiveRoots += meshSearchPaths_;
    const QString home = QDir::homePath();
    effectiveRoots << QDir(home).filePath(QStringLiteral(".rigsofrods"))
                   << QDir(home).filePath(QStringLiteral(".local/share/rigsofrods"))
                   << QDir(home).filePath(QStringLiteral("Documents/Rigs of Rods"))
                   << QDir(home).filePath(QStringLiteral("Games/Rigs of Rods"))
                   << QStringLiteral("/usr/share/rigsofrods");
    effectiveRoots.removeDuplicates();
    qDebug().noquote() << QStringLiteral("[NB Editor][assets] document=\"%1\" customSearchPaths=%2 effectiveRoots=%3")
        .arg(document_->sourcePath, meshSearchPaths_.join(QStringLiteral(" | ")), effectiveRoots.join(QStringLiteral(" | ")));
    if (!document_->submeshMaterialName.isEmpty()) {
        submeshTexturePath_ = MeshAssetLoader::resolveMaterialTexture(
            document_->submeshMaterialName, document_->sourcePath,
            meshSearchPaths_, document_->managedMaterialTextures);
        if (!submeshTexturePath_.isEmpty()) {
            qDebug().noquote() << QStringLiteral("[NB Editor][submesh material] RESOLVED material=\"%1\" texture=\"%2\"")
                .arg(document_->submeshMaterialName, submeshTexturePath_);
        } else {
            qWarning().noquote() << QStringLiteral("[NB Editor][submesh material] NOT_FOUND material=\"%1\"; checked managedmaterials, direct texture paths, .material scripts, and asset search paths. This may be a non-textured material such as tracks/trans")
                .arg(document_->submeshMaterialName);
        }
    }
    QStringList managedKeys = document_->managedMaterialTextures.keys();
    std::sort(managedKeys.begin(), managedKeys.end());
    qDebug() << "[NB Editor][assets] managedmaterial entries:" << managedKeys.size();
    for (const QString &key : managedKeys) {
        qDebug().noquote() << QStringLiteral("[NB Editor][managedmaterial] name=\"%1\" textureRef=\"%2\"")
            .arg(key, document_->managedMaterialTextures.value(key));
    }

    // A wheel material is resolved in this order: managedmaterials of the truck, an
    // OGRE .material script in the search paths, and finally the textures of the
    // game itself (standard tracks/wheelface, tracks/wheelband1, ... materials).
    const auto resolveWheelTexture = [this](const QString &materialName) -> QString {
        if (materialName.isEmpty()) return {};
        const QString managed = document_->managedMaterialTextures.value(materialName.toLower());
        if (!managed.isEmpty()) {
            const QString path = MeshAssetLoader::resolveTextureAsset(managed, document_->sourcePath, meshSearchPaths_);
            if (!path.isEmpty()) return path;
        }
        const QString scripted = MeshAssetLoader::resolveMaterialTexture(materialName, document_->sourcePath,
                                                                         meshSearchPaths_,
                                                                         document_->managedMaterialTextures);
        if (!scripted.isEmpty()) return scripted;
        return gameTexturePathForMaterial(materialName);
    };
    for (const Wheel &wheel : document_->wheels) {
        const QString bandMaterial = wheel.bandMaterial.isEmpty() ? wheel.materialName : wheel.bandMaterial;
        const QString texturePath = resolveWheelTexture(bandMaterial);
        if (!texturePath.isEmpty()) wheelMaterialTextures_.insert(wheel.sourceLine, texturePath);
        else if (!bandMaterial.isEmpty()) qWarning().noquote() << QStringLiteral("[NB Editor][wheel texture] NOT_FOUND line=%1 material=\"%2\"")
            .arg(wheel.sourceLine + 1).arg(bandMaterial);
        const QString facePath = resolveWheelTexture(wheel.faceMaterial);
        if (!facePath.isEmpty()) wheelFaceTextures_.insert(wheel.sourceLine, facePath);
        qDebug().noquote() << QStringLiteral("[NB Editor][wheel] line=%1 section=%2 nodes=(%3,%4) radius=%5 rimRadius=%6 material=\"%7\" texture=\"%8\"")
            .arg(wheel.sourceLine + 1).arg(wheel.section, wheel.nodeA, wheel.nodeB)
            .arg(wheel.tireRadius, 0, 'f', 4).arg(wheel.rimRadius, 0, 'f', 4)
            .arg(wheel.materialName, texturePath.isEmpty() ? QStringLiteral("<none>") : texturePath);
    }

    for (const MeshInstance &instance : document_->meshes) {
        if (!meshVisibility_.contains(instance.id)) meshVisibility_.insert(instance.id, true);
        if (!meshOpacity_.contains(instance.id)) meshOpacity_.insert(instance.id, 100);
        if (!meshLoadingEnabled_) {
            meshLoadErrors_.insert(instance.id, QStringLiteral("Mesh loading is switched off in this view"));
            continue;
        }
        const QString lookupKey = instance.assetName.toLower();
        QString path = assetResolutionCache_.value(lookupKey);
        if (path.isEmpty() && !assetResolutionCache_.contains(lookupKey)) {
            path = findMeshAsset(instance.assetName);
            // Do not cache misses: the asset directory may be added/extracted
            // later while the same truck is open, and a rescan must be able to find it.
            if (!path.isEmpty()) assetResolutionCache_.insert(lookupKey, path);
        }
        if (path.isEmpty()) {
            meshLoadErrors_.insert(instance.id, QStringLiteral("Asset not found in search paths"));
            qWarning().noquote() << QStringLiteral("[NB Editor][mesh asset] NOT_FOUND id=\"%1\" section=%2 asset=\"%3\" roots=\"%4\"")
                .arg(instance.id, instance.section, instance.assetName, effectiveRoots.join(QStringLiteral(" | ")));
            continue;
        }
        path = QFileInfo(path).absoluteFilePath();
        meshResolvedPaths_.insert(instance.id, path);
        if (meshGeometryCache_.contains(path) && !meshGeometryCache_.value(path).loaded) {
            meshLoadErrors_.insert(instance.id, meshGeometryCache_.value(path).error);
        }
        const QString managedTexture = document_->managedMaterialTextures.value(instance.materialName.toLower());
        if (!managedTexture.isEmpty()) {
            const QString texturePath = MeshAssetLoader::resolveTextureAsset(managedTexture, path, meshSearchPaths_);
            if (!texturePath.isEmpty()) meshResolvedMaterialTextures_.insert(instance.id, texturePath);
            else qWarning().noquote() << QStringLiteral("[NB Editor][mesh texture] NOT_FOUND instance=\"%1\" asset=\"%2\" material=\"%3\" textureRef=\"%4\"")
                .arg(instance.id, instance.assetName, instance.materialName, managedTexture);
        }
        qDebug().noquote() << QStringLiteral("[NB Editor][mesh asset] RESOLVED id=\"%1\" section=%2 asset=\"%3\" path=\"%4\" material=\"%5\"")
            .arg(instance.id, instance.section, instance.assetName, path, instance.materialName);
        if (!meshGeometryCache_.contains(path) && !pendingMeshAssetPaths_.contains(path)) {
            pendingMeshAssetPaths_.push_back(path);
        }
    }

    int submeshUvTriangles = 0;
    for (const Triangle &triangle : document_->triangles) {
        if (triangle.submeshIndex < 0 || triangle.submeshIndex >= document_->submeshes.size()) continue;
        const CabSubmesh &submesh = document_->submeshes.at(triangle.submeshIndex);
        if (findCabUv(submesh, triangle.nodeA)
            && findCabUv(submesh, triangle.nodeB)
            && findCabUv(submesh, triangle.nodeC)) {
            ++submeshUvTriangles;
        }
    }
    qDebug().noquote() << QStringLiteral("[NB Editor][submesh] enabled=%1 material=\"%2\" texture=\"%3\" triangles=%4 uvComplete=%5 submeshes=%6")
        .arg(showSubmeshTextures_ ? QStringLiteral("true") : QStringLiteral("false"),
             document_->submeshMaterialName,
             submeshTexturePath_.isEmpty() ? QStringLiteral("<not resolved>") : submeshTexturePath_)
        .arg(document_->triangles.size()).arg(submeshUvTriangles).arg(document_->submeshes.size());
    for (int submeshIndex = 0; submeshIndex < document_->submeshes.size(); ++submeshIndex) {
        const CabSubmesh &submesh = document_->submeshes.at(submeshIndex);
        int cabCount = 0;
        int texturedCount = 0;
        for (const Triangle &triangle : document_->triangles) {
            if (triangle.submeshIndex != submeshIndex) continue;
            ++cabCount;
            if (findCabUv(submesh, triangle.nodeA)
                && findCabUv(submesh, triangle.nodeB)
                && findCabUv(submesh, triangle.nodeC)) {
                ++texturedCount;
            }
        }
        QStringList sampleUvRows;
        const qsizetype sampleCount = std::min<qsizetype>(8, submesh.texcoords.size());
        for (qsizetype row = 0; row < sampleCount; ++row) {
            const CabTexcoord &coordinate = submesh.texcoords.at(row);
            sampleUvRows.push_back(QStringLiteral("%1@%2,%3")
                .arg(coordinate.nodeId)
                .arg(coordinate.uv.x(), 0, 'f', 4)
                .arg(coordinate.uv.y(), 0, 'f', 4));
        }
        QString sampleTriangle;
        for (const Triangle &triangle : document_->triangles) {
            if (triangle.submeshIndex != submeshIndex) continue;
            sampleTriangle = QStringLiteral("%1,%2,%3")
                .arg(triangle.nodeA, triangle.nodeB, triangle.nodeC);
            break;
        }
        qDebug().noquote() << QStringLiteral("[NB Editor][submesh range] index=%1 cabTriangles=%2 texcoordRows=%3 uvComplete=%4 backmesh=%5 firstCab=\"%6\" firstUV=\"%7\"")
            .arg(submeshIndex).arg(cabCount).arg(submesh.texcoords.size()).arg(texturedCount)
            .arg(submesh.backmesh ? QStringLiteral("true") : QStringLiteral("false"),
                 sampleTriangle, sampleUvRows.join(QStringLiteral(" | ")));
    }
    if (submeshTexturePath_.isEmpty() || submeshUvTriangles == 0) {
        qWarning().noquote() << QStringLiteral("[NB Editor][submesh] RENDER_DISABLED reason=%1")
            .arg(submeshTexturePath_.isEmpty() ? QStringLiteral("material has no resolved texture")
                                               : QStringLiteral("no cab triangle has three matching UV node IDs in its submesh range"));
    }

    const quint64 generation = meshLoadGeneration_;
    if (!pendingMeshAssetPaths_.isEmpty()) {
        qDebug().noquote() << QStringLiteral("[NB Editor][mesh asset] QUEUED uniqueAssets=%1; loading incrementally to keep the editor responsive")
            .arg(pendingMeshAssetPaths_.size());
        QTimer::singleShot(0, this, [this, generation] {
            if (!shuttingDown_ && generation == meshLoadGeneration_) loadNextMeshAsset();
        });
    }
} 

void Viewport3D::loadNextMeshAsset()
{
    if (shuttingDown_ || meshLoadWatcher_) return;

    if (!document_ || pendingMeshAssetIndex_ >= pendingMeshAssetPaths_.size()) {
        if (!pendingMeshAssetPaths_.isEmpty()) {
            const int total = pendingMeshAssetPaths_.size();
            int loaded = 0;
            int failed = 0;
            for (const QString &path : pendingMeshAssetPaths_) {
                const auto it = meshGeometryCache_.constFind(path);
                if (it != meshGeometryCache_.cend() && it->loaded) ++loaded;
                else ++failed;
            }
            qDebug().noquote() << QStringLiteral("[NB Editor][mesh asset] QUEUE_COMPLETE total=%1 loaded=%2 failed=%3")
                .arg(total).arg(loaded).arg(failed);
            pendingMeshAssetPaths_.clear();
            pendingMeshAssetIndex_ = 0;
            gpuMeshBuffersDirty_ = true;
        }
        update();
        return;
    }

    const QString path = pendingMeshAssetPaths_.at(pendingMeshAssetIndex_++);
    if (meshGeometryCache_.contains(path)) {
        const MeshGeometry &geometry = meshGeometryCache_[path];
        for (const MeshInstance &instance : document_->meshes) {
            if (meshResolvedPaths_.value(instance.id) != path) continue;
            if (!geometry.loaded) {
                meshLoadErrors_.insert(instance.id, geometry.error);
                continue;
            }
            const QString transformError = meshTransformError(instance);
            if (!transformError.isEmpty()) meshLoadErrors_.insert(instance.id, transformError);
        }
        update();
        const quint64 generation = meshLoadGeneration_;
        QTimer::singleShot(0, this, [this, generation] {
            if (!shuttingDown_ && generation == meshLoadGeneration_) loadNextMeshAsset();
        });
        return;
    }

    qDebug().noquote() << QStringLiteral("[NB Editor][mesh asset] IMPORT_START progress=%1/%2 path=\"%3\" (shared in-process cache)")
        .arg(pendingMeshAssetIndex_).arg(pendingMeshAssetPaths_.size()).arg(path);

    const quint64 generation = meshLoadGeneration_;
    const QStringList searchPaths = meshSearchPaths_;
    const QHash<QString, QString> managedTextures = document_->managedMaterialTextures;
    auto *watcher = new QFutureWatcher<MeshGeometry>(this);
    meshLoadWatcher_ = watcher;
    const auto cancelFlag = std::make_shared<std::atomic_bool>(false);
    meshLoadCancelFlag_ = cancelFlag;
    connect(watcher, &QFutureWatcher<MeshGeometry>::finished, this,
            [this, watcher, path, generation, cancelFlag] {
        const MeshGeometry geometry = watcher->result();
        watcher->deleteLater();
        if (meshLoadWatcher_ == watcher) meshLoadWatcher_ = nullptr;
        if (meshLoadCancelFlag_ == cancelFlag) meshLoadCancelFlag_.reset();
        if (shuttingDown_) return;

        // A user may open another truck while this file is importing. Never apply
        // stale results to the new document, but resume its pending queue.
        if (generation != meshLoadGeneration_) {
            const quint64 currentGeneration = meshLoadGeneration_;
            QTimer::singleShot(0, this, [this, currentGeneration] {
                if (!shuttingDown_ && currentGeneration == meshLoadGeneration_) loadNextMeshAsset();
            });
            return;
        }
        if (!document_) return;

        meshGeometryCache_.insert(path, geometry);
        if (!geometry.loaded) {
            QString errorText = geometry.error;
            errorText.replace(QLatin1Char('\n'), QStringLiteral(" | "));
            qWarning().noquote() << QStringLiteral("[NB Editor][mesh asset] IMPORT_FAILED path=\"%1\" reason=\"%2\"")
                .arg(path, errorText);
        } else {
            qDebug().noquote() << QStringLiteral("[NB Editor][mesh asset] IMPORT_OK path=\"%1\" triangles=%2 vertices=%3 materials=%4")
                .arg(path).arg(geometry.faces.size()).arg(geometry.vertices.size()).arg(geometry.materials.size());
        }

        for (const MeshInstance &instance : document_->meshes) {
            if (meshResolvedPaths_.value(instance.id) != path) continue;
            if (!geometry.loaded) {
                meshLoadErrors_.insert(instance.id, geometry.error);
                continue;
            }
            const QString transformError = meshTransformError(instance);
            if (!transformError.isEmpty()) {
                meshLoadErrors_.insert(instance.id, transformError);
                qWarning().noquote() << QStringLiteral("[NB Editor][mesh transform] FAIL id=\"%1\" asset=\"%2\" reason=\"%3\"")
                    .arg(instance.id, instance.assetName, transformError);
            }
        }

        // Build once as soon as the first asset is available, then rebuild in
        // batches. This provides visible progress without doing a full-scene GPU
        // rebuild for every one of dozens of flexbody assets.
        ++meshAssetsSinceGpuRebuild_;
        // The throttle is time based: native imports finish in milliseconds, so a
        // fixed "every 8 meshes" rule would still rebuild the whole scene many
        // times per second on a fast machine.
        if (!initialMeshBatchBuilt_ || !meshRebuildTimer_.isValid() || meshRebuildTimer_.elapsed() >= 400
            || pendingMeshAssetIndex_ >= pendingMeshAssetPaths_.size()) {
            gpuMeshBuffersDirty_ = true;
            initialMeshBatchBuilt_ = true;
            meshAssetsSinceGpuRebuild_ = 0;
            meshRebuildTimer_.restart();
        }
        update();
        const quint64 nextGeneration = meshLoadGeneration_;
        QTimer::singleShot(0, this, [this, nextGeneration] {
            if (!shuttingDown_ && nextGeneration == meshLoadGeneration_) loadNextMeshAsset();
        });
    });
    watcher->setFuture(QtConcurrent::run([path, searchPaths, managedTextures, cancelFlag] {
        MeshGeometry geometry = MeshAssetLoader::load(path, searchPaths, managedTextures, cancelFlag);
        // Decode this mesh's textures here, on the worker thread, so the GUI
        // thread does not stall on DDS/PNG decoding the first time it draws.
        for (const MeshMaterial &material : std::as_const(geometry.materials)) {
            if (cancelFlag->load(std::memory_order_relaxed)) break;
            if (!material.texturePath.isEmpty()) textureImageHasTransparency(material.texturePath);
        }
        return geometry;
    }));
}

QString Viewport3D::meshTransformError(const MeshInstance &instance) const
{
    if (!document_) return QStringLiteral("No truck document is open");
    if (instance.wheelMesh) {
        const bool hasA = document_->findNode(instance.nodeA) != nullptr;
        const bool hasB = document_->findNode(instance.nodeB) != nullptr;
        if (!hasA || !hasB) {
            QStringList missing;
            if (!hasA) missing.push_back(instance.nodeA);
            if (!hasB) missing.push_back(instance.nodeB);
            return QStringLiteral("Missing wheel anchor node(s): %1").arg(missing.join(QStringLiteral(", ")));
        }
        const Node *a = document_->findNode(instance.nodeA);
        const Node *b = document_->findNode(instance.nodeB);
        if (std::sqrt(dot(subtract(b->position, a->position), subtract(b->position, a->position))) < 1.0e-6) {
            return QStringLiteral("Wheel anchor nodes have the same position");
        }
        return {};
    }

    // RoR props can refer to nodes that are generated by another included file
    // or use an optional direction node. Keep the mesh visible when only a
    // direction anchor is unavailable; use a stable world-axis fallback.
    // Missing one attachment ID is common in incomplete truck files or when
    // referenced nodes are provided by an include that the viewer did not load.
    // Keep the model available and use whichever anchor remains below.
    return {};
}

Vec3 Viewport3D::transformMeshVertex(const MeshInstance &instance, const Vec3 &localPosition,
                                     const MeshGeometry &geometry) const
{
    if (!document_) return {};

    if (instance.wheelMesh) {
        const Node *nodeA = document_->findNode(instance.nodeA);
        const Node *nodeB = document_->findNode(instance.nodeB);
        if (!nodeA || !nodeB) return {};
        const Vec3 center = scale(add(nodeA->position, nodeB->position), 0.5);
        const Vec3 axle = normalized(subtract(nodeB->position, nodeA->position));
        const Vec3 reference = std::abs(axle.y) < 0.9 ? Vec3{0.0, 1.0, 0.0} : Vec3{0.0, 0.0, 1.0};
        const Vec3 radialU = normalized(cross(axle, reference));
        const Vec3 radialV = normalized(cross(axle, radialU));

        const double spans[3] = {
            geometry.boundsMaximum.x - geometry.boundsMinimum.x,
            geometry.boundsMaximum.y - geometry.boundsMinimum.y,
            geometry.boundsMaximum.z - geometry.boundsMinimum.z
        };
        // Do not assume the axle is always the shortest local mesh axis. Some
        // RoR wheel assets are wider than their diameter. Choose the axis whose
        // width-to-diameter ratio best matches the in-truck wheel dimensions.
        const double axleLength = std::sqrt(dot(subtract(nodeB->position, nodeA->position),
                                                subtract(nodeB->position, nodeA->position)));
        const double targetAspect = axleLength / std::max(2.0 * instance.targetRadius, 1.0e-6);
        int axialAxis = 0;
        double bestAspectError = std::numeric_limits<double>::infinity();
        for (int candidate = 0; candidate < 3; ++candidate) {
            const int radialA = (candidate + 1) % 3;
            const int radialB = (candidate + 2) % 3;
            const double radialMean = std::max((spans[radialA] + spans[radialB]) * 0.5, 1.0e-6);
            const double aspect = std::max(spans[candidate], 1.0e-6) / radialMean;
            const double aspectError = std::abs(std::log(std::max(aspect, 1.0e-6)
                                                         / std::max(targetAspect, 1.0e-6)));
            if (aspectError < bestAspectError) {
                bestAspectError = aspectError;
                axialAxis = candidate;
            }
        }
        const int radialAxisA = (axialAxis + 1) % 3;
        const int radialAxisB = (axialAxis + 2) % 3;
        const double mid[3] = {
            (geometry.boundsMinimum.x + geometry.boundsMaximum.x) * 0.5,
            (geometry.boundsMinimum.y + geometry.boundsMaximum.y) * 0.5,
            (geometry.boundsMinimum.z + geometry.boundsMaximum.z) * 0.5
        };
        const double coordinate[3] = {localPosition.x, localPosition.y, localPosition.z};
        const double halfAxial = std::max(spans[axialAxis] * 0.5, 1.0e-6);
        const double halfA = std::max(spans[radialAxisA] * 0.5, 1.0e-6);
        const double halfB = std::max(spans[radialAxisB] * 0.5, 1.0e-6);
        const double radius = std::max(instance.targetRadius, 0.01);
        // RoR defines wheel mesh width from the actual axle node separation.
        // The CSV width field is commonly a compatibility placeholder (-1).
        const double halfWidth = std::max(std::sqrt(dot(subtract(nodeB->position, nodeA->position),
                                                        subtract(nodeB->position, nodeA->position))) * 0.5,
                                          radius * 0.05);
        const double axialOffset = (coordinate[axialAxis] - mid[axialAxis]) / halfAxial * halfWidth;
        const double radialA = (coordinate[radialAxisA] - mid[radialAxisA]) / halfA * radius;
        const double radialB = (coordinate[radialAxisB] - mid[radialAxisB]) / halfB * radius;
        return add(center, add(scale(axle, axialOffset), add(scale(radialU, radialA), scale(radialV, radialB))));
    }

    const Node *reference = document_->findNode(instance.referenceNode);
    const Node *xNode = document_->findNode(instance.xDirectionNode);
    const Node *yNode = document_->findNode(instance.yDirectionNode);
    if (!reference) reference = xNode ? xNode : yNode;
    if (!reference) return localPosition;

    // OGRE/RoR attachment convention: local X follows the first direction
    // vector, local Y follows the attachment-plane normal, and local Z follows
    // the second in-plane direction. Keep this mapping: swapping Y/Z rotates
    // most body parts 90 degrees around Z.
    Vec3 xVector = xNode ? subtract(xNode->position, reference->position) : Vec3{1.0, 0.0, 0.0};
    Vec3 yVector = yNode ? subtract(yNode->position, reference->position) : Vec3{0.0, 0.0, 1.0};
    if (dot(xVector, xVector) < 1.0e-10) xVector = {1.0, 0.0, 0.0};
    if (dot(yVector, yVector) < 1.0e-10) yVector = {0.0, 0.0, 1.0};
    const Vec3 basisX = normalized(xVector);
    Vec3 normalVector = cross(yVector, xVector);
    // Some flexbodies use a generated wheel-ring node as the third anchor;
    // that node may not be present in the static .truck node table. In that
    // case the fallback direction can be parallel to xVector (typically both
    // point along Z), which would collapse the mesh onto a line. Choose a
    // deterministic orthogonal reference axis instead of producing a zero basis.
    if (dot(normalVector, normalVector) < 1.0e-10) {
        const Vec3 fallbackAxis = std::abs(basisX.y) < 0.9
            ? Vec3{0.0, 1.0, 0.0} : Vec3{1.0, 0.0, 0.0};
        normalVector = cross(fallbackAxis, basisX);
    }
    Vec3 basisY = normalized(normalVector);
    if (dot(basisY, basisY) < 1.0e-10) basisY = {0.0, 1.0, 0.0};
    Vec3 basisZ = normalized(cross(basisX, basisY));
    if (dot(basisZ, basisZ) < 1.0e-10) basisZ = {0.0, 0.0, 1.0};

    const Vec3 origin = add(add(reference->position,
                                add(scale(xVector, instance.xOffset), scale(yVector, instance.yOffset))),
                            scale(basisY, instance.zOffset));
    const Vec3 rotated = rotateEulerDegrees(localPosition, instance.rotationX, instance.rotationY, instance.rotationZ);
    return add(origin, add(scale(basisX, rotated.x), add(scale(basisY, rotated.y), scale(basisZ, rotated.z))));
}

bool Viewport3D::hasLoadedWheelMesh(int sourceLine, int meshRole) const
{
    if (!document_) return false;
    double rimRadius = 0.0;
    for (const Wheel &wheel : document_->wheels) {
        if (wheel.sourceLine == sourceLine) {
            rimRadius = wheel.rimRadius;
            break;
        }
    }
    // A successfully loaded external wheel mesh replaces its procedural counterpart
    // even while hidden or transparent; otherwise toggling the mesh would make a
    // different procedural wheel appear in its place. Missing assets still fall back.
    for (const MeshInstance &instance : document_->meshes) {
        if (!instance.wheelMesh || (instance.sourceLine != sourceLine && instance.wheelSourceLine != sourceLine)) continue;
        const QString path = meshResolvedPaths_.value(instance.id);
        if (path.isEmpty() || !meshGeometryCache_.value(path).loaded) continue;
        const bool isTireMesh = instance.targetRadius > rimRadius + 1.0e-5;
        if (meshRole == 0 || (meshRole == 1 && isTireMesh) || (meshRole == 2 && !isTireMesh)) return true;
    }
    return false;
}

void Viewport3D::setSelectedNode(const QString &id)
{
    setSelectedNodes(id.isEmpty() ? QStringList{} : QStringList{id}, id);
}

void Viewport3D::setSelectedNodes(const QStringList &ids, const QString &focusNode)
{
    selectedNodeIds_.clear();
    for (const QString &id : ids) {
        if (document_ && document_->findNode(id) && !selectedNodeIds_.contains(id)) {
            selectedNodeIds_.push_back(id);
        }
    }
    activeNode_ = selectedNodeIds_.contains(focusNode)
        ? focusNode
        : (selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last());
    selectedLinkKeys_.clear();
    selectedTriangleKeys_.clear();
    if (!selectedNodeIds_.isEmpty()) {
        selectedBeamNodeA_.clear();
        selectedBeamNodeB_.clear();
        selectedBeamSection_.clear();
        selectedBeamSourceLine_ = -1;
        selectedBeamIdentityFound_ = false;
    }
    update();
}

QStringList Viewport3D::selectedNodeIds() const
{
    return selectedNodeIds_;
}

QHash<QString, Vec3> Viewport3D::takeTransformBeforePositions()
{
    QHash<QString, Vec3> result = lastTransformBeforePositions_;
    lastTransformBeforePositions_.clear();
    return result;
}

void Viewport3D::setMoveStep(double step)
{
    if (std::isfinite(step) && step > 0.0) moveStep_ = step;
}

void Viewport3D::setSelectedBeam(int sourceLine, const QString &section,
                                 const QString &nodeA, const QString &nodeB)
{
    selectedNodeIds_.clear();
    selectedLinkKeys_.clear();
    selectedTriangleKeys_.clear();
    activeNode_.clear();
    selectedBeamSourceLine_ = sourceLine;
    selectedBeamSection_ = section;
    selectedBeamNodeA_ = nodeA;
    selectedBeamNodeB_ = nodeB;
    selectedBeamIdentityFound_ = false;
    if (document_) {
        for (const Link &beam : document_->links) {
            const bool sameDirection = beam.nodeA == nodeA && beam.nodeB == nodeB;
            const bool reverseDirection = beam.nodeA == nodeB && beam.nodeB == nodeA;
            if (beam.section == section && (sameDirection || reverseDirection)) {
                selectedBeamIdentityFound_ = true;
                break;
            }
        }
    }
    update();
}

void Viewport3D::clearSelection()
{
    selectedNodeIds_.clear();
    selectedLinkKeys_.clear();
    selectedTriangleKeys_.clear();
    activeNode_.clear();
    selectedBeamNodeA_.clear();
    selectedBeamNodeB_.clear();
    selectedBeamSection_.clear();
    selectedBeamSourceLine_ = -1;
    selectedBeamIdentityFound_ = false;
    dragAxis_ = -1;
    dragOriginalPositions_.clear();
    selectionBoxActive_ = false;
    selectionBoxOriginalSelection_.clear();
    update();
}

bool Viewport3D::isSelectedBeam(const Link &beam) const
{
    if (selectedBeamIdentityFound_) {
        const bool sameDirection = beam.nodeA == selectedBeamNodeA_ && beam.nodeB == selectedBeamNodeB_;
        const bool reverseDirection = beam.nodeA == selectedBeamNodeB_ && beam.nodeB == selectedBeamNodeA_;
        return beam.section == selectedBeamSection_ && (sameDirection || reverseDirection);
    }

    // If the selected beam row itself is being edited, keep its highlight
    // anchored to that source row until the edited topology parses again.
    return selectedBeamSourceLine_ >= 0 && beam.sourceLine == selectedBeamSourceLine_
        && beam.section == selectedBeamSection_;
}

void Viewport3D::focusNode(const QString &id)
{
    if (!document_) return;
    const Node *node = document_->findNode(id);
    if (!node) return;
    target_ = node->position;
    update();
}

void Viewport3D::fitCamera()
{
    if (!document_ || document_->nodes.isEmpty()) {
        target_ = {};
        distance_ = 15.0;
        update();
        return;
    }

    Vec3 minimum = document_->nodes.front().position;
    Vec3 maximum = minimum;
    for (const Node &node : document_->nodes) {
        minimum.x = std::min(minimum.x, node.position.x);
        minimum.y = std::min(minimum.y, node.position.y);
        minimum.z = std::min(minimum.z, node.position.z);
        maximum.x = std::max(maximum.x, node.position.x);
        maximum.y = std::max(maximum.y, node.position.y);
        maximum.z = std::max(maximum.z, node.position.z);
    }
    for (const Wheel &wheel : document_->wheels) {
        const Node *a = document_->findNode(wheel.nodeA);
        const Node *b = document_->findNode(wheel.nodeB);
        if (!a || !b) continue;
        const double r = wheel.tireRadius;
        minimum.x = std::min({minimum.x, a->position.x - r, b->position.x - r});
        minimum.y = std::min({minimum.y, a->position.y - r, b->position.y - r});
        minimum.z = std::min({minimum.z, a->position.z - r, b->position.z - r});
        maximum.x = std::max({maximum.x, a->position.x + r, b->position.x + r});
        maximum.y = std::max({maximum.y, a->position.y + r, b->position.y + r});
        maximum.z = std::max({maximum.z, a->position.z + r, b->position.z + r});
    }
    // Include imported mesh bounds in the camera framing. Some RoR props and
    // flexbodies extend beyond the node cloud, so fitting nodes alone can hide them.
    if (document_) {
        for (const MeshInstance &instance : document_->meshes) {
            if (!meshTransformError(instance).isEmpty()) continue;
            const QString path = meshResolvedPaths_.value(instance.id);
            const auto geometryIt = meshGeometryCache_.constFind(path);
            if (path.isEmpty() || geometryIt == meshGeometryCache_.cend() || !geometryIt->loaded) continue;
            for (const MeshVertex &vertex : geometryIt->vertices) {
                const Vec3 world = transformMeshVertex(instance, vertex.position, geometryIt.value());
                minimum.x = std::min(minimum.x, world.x);
                minimum.y = std::min(minimum.y, world.y);
                minimum.z = std::min(minimum.z, world.z);
                maximum.x = std::max(maximum.x, world.x);
                maximum.y = std::max(maximum.y, world.y);
                maximum.z = std::max(maximum.z, world.z);
            }
        }
    }
    target_ = {(minimum.x + maximum.x) * 0.5,
               (minimum.y + maximum.y) * 0.5,
               (minimum.z + maximum.z) * 0.5};
    const double span = std::max({maximum.x - minimum.x, maximum.y - minimum.y, maximum.z - minimum.z, 1.0});
    distance_ = std::max(span * 2.7, 5.0);
    yaw_ = 35.0;
    pitch_ = 22.0;
    update();
}

Viewport3D::ProjectedPoint Viewport3D::project(const Vec3 &position) const
{
    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const Vec3 relative = subtract(position, target_);

    const Vec3 right{std::cos(yaw), 0.0, -std::sin(yaw)};
    const Vec3 up{-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)};
    const Vec3 toCamera{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};

    const double depth = dot(relative, toCamera);
    const double cameraDepth = distance_ - depth;
    if (!orthographic_ && cameraDepth <= nearPlane()) {
        return {{}, depth, false};
    }

    const double factor = pixelsPerUnitAt(cameraDepth);
    const double sx = width() * 0.5 + dot(relative, right) * factor;
    const double sy = height() * 0.5 - dot(relative, up) * factor;
    return {{sx, sy}, depth, true};
}

void Viewport3D::drawGrid(QPainter &painter, const Vec3 &minimum, const Vec3 &maximum)
{
    const double span = std::max({maximum.x - minimum.x, maximum.z - minimum.z, 1.0});
    const double step = niceGridStep(span);
    const double extent = std::max(span * 0.9, step * 8.0);
    const double floorY = minimum.y;
    const double startX = std::floor((target_.x - extent) / step) * step;
    const double endX = std::ceil((target_.x + extent) / step) * step;
    const double startZ = std::floor((target_.z - extent) / step) * step;
    const double endZ = std::ceil((target_.z + extent) / step) * step;

    painter.save();
    QPen gridPen(QColor(55, 66, 82, 160), 1.0);
    painter.setPen(gridPen);

    const int countX = std::min(90, static_cast<int>((endX - startX) / step) + 1);
    const int countZ = std::min(90, static_cast<int>((endZ - startZ) / step) + 1);
    for (int i = 0; i < countX; ++i) {
        const double x = startX + i * step;
        const auto a = project({x, floorY, startZ});
        const auto b = project({x, floorY, endZ});
        if (a.visible && b.visible) painter.drawLine(a.screen, b.screen);
    }
    for (int i = 0; i < countZ; ++i) {
        const double z = startZ + i * step;
        const auto a = project({startX, floorY, z});
        const auto b = project({endX, floorY, z});
        if (a.visible && b.visible) painter.drawLine(a.screen, b.screen);
    }

    QPen xAxis(QColor(205, 85, 85, 190), 1.4);
    QPen zAxis(QColor(80, 160, 230, 190), 1.4);
    painter.setPen(xAxis);
    const auto xa = project({startX, floorY, 0.0});
    const auto xb = project({endX, floorY, 0.0});
    if (xa.visible && xb.visible) painter.drawLine(xa.screen, xb.screen);
    painter.setPen(zAxis);
    const auto za = project({0.0, floorY, startZ});
    const auto zb = project({0.0, floorY, endZ});
    if (za.visible && zb.visible) painter.drawLine(za.screen, zb.screen);
    painter.restore();
}

void Viewport3D::drawCabTriangles(QPainter &painter)
{
    if (!document_ || (!showCabTriangles_ && !showSubmeshTextures_) || document_->triangles.isEmpty()) return;

    struct TriangleDraw {
        QPolygonF polygon;
        double depth = 0.0;
        bool contact = false;
        bool textured = false;
        bool blackBackface = false;
        QString texturePath;
        QPointF uvA;
        QPointF uvB;
        QPointF uvC;
    };
    QVector<TriangleDraw> visible;
    visible.reserve(document_->triangles.size());
    const double cameraYaw = qDegreesToRadians(yaw_);
    const double cameraPitch = qDegreesToRadians(pitch_);
    const Vec3 toCamera{std::cos(cameraPitch) * std::sin(cameraYaw),
                        std::sin(cameraPitch),
                        std::cos(cameraPitch) * std::cos(cameraYaw)};

    for (const Triangle &triangle : document_->triangles) {
        const Node *a = document_->findNode(triangle.nodeA);
        const Node *b = document_->findNode(triangle.nodeB);
        const Node *c = document_->findNode(triangle.nodeC);
        if (!a || !b || !c) continue;
        const ProjectedPoint pa = project(a->position);
        const ProjectedPoint pb = project(b->position);
        const ProjectedPoint pc = project(c->position);
        if (!pa.visible || !pb.visible || !pc.visible) continue;

        TriangleDraw draw;
        draw.polygon << pa.screen << pb.screen << pc.screen;
        draw.depth = (pa.depth + pb.depth + pc.depth) / 3.0;
        if (!submeshTexturePath_.isEmpty() && triangle.submeshIndex >= 0
            && triangle.submeshIndex < document_->submeshes.size()) {
            const CabSubmesh &submesh = document_->submeshes.at(triangle.submeshIndex);
            const QPointF *uvA = findCabUv(submesh, triangle.nodeA);
            const QPointF *uvB = findCabUv(submesh, triangle.nodeB);
            const QPointF *uvC = findCabUv(submesh, triangle.nodeC);
            if (uvA && uvB && uvC) {
                const Vec3 normal = cross(subtract(b->position, a->position),
                                          subtract(c->position, a->position));
                const bool frontFace = dot(normal, toCamera) > 0.0;
                if (!frontFace) {
                    if (!submesh.backmesh) continue;
                    draw.blackBackface = true;
                } else {
                    draw.textured = true;
                    draw.texturePath = submeshTexturePath_;
                    draw.uvA = *uvA;
                    draw.uvB = *uvB;
                    draw.uvC = *uvC;
                }
            }
        }
        const QStringList optionParts = triangle.options.split(QLatin1Char(','), Qt::SkipEmptyParts);
        draw.contact = std::any_of(optionParts.cbegin(), optionParts.cend(), [](const QString &option) {
            return option.trimmed().compare(QStringLiteral("c"), Qt::CaseInsensitive) == 0;
        });
        visible.push_back(draw);
    }

    std::sort(visible.begin(), visible.end(), [](const TriangleDraw &a, const TriangleDraw &b) {
        return a.depth < b.depth;
    });

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const TriangleDraw &triangle : visible) {
        if (triangle.blackBackface) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::black);
            painter.drawPolygon(triangle.polygon);
            continue;
        }
        const QColor fill = triangle.contact ? QColor(66, 135, 164, 76) : QColor(83, 102, 128, 42);
        const QColor edge = triangle.contact ? QColor(102, 190, 219, 125) : QColor(126, 150, 183, 66);
        bool drewTexture = false;
        if (showSubmeshTextures_ && triangle.textured) {
            if (!textureCache_.contains(triangle.texturePath))
                textureCache_.insert(triangle.texturePath, loadTextureImageCached(triangle.texturePath));
            const QImage &image = textureCache_.value(triangle.texturePath);
            if (!image.isNull()) {
                drawTexturedTriangle(painter, image,
                                     triangle.polygon.at(0), triangle.polygon.at(1), triangle.polygon.at(2),
                                     triangle.uvA, triangle.uvB, triangle.uvC, 1.0, true);
                drewTexture = true;
            }
        }
        if (drewTexture) {
            if (!showCabTriangles_) continue;
            painter.setBrush(Qt::NoBrush);
        } else {
            if (!showCabTriangles_) continue;
            painter.setBrush(fill);
        }
        painter.setPen(QPen(edge, 0.8));
        painter.drawPolygon(triangle.polygon);
    }
    painter.restore();
}

void Viewport3D::rebuildGpuMeshBuffers()
{
    if (!gpuPipelineReady_ || !glFunctions_) return;
    gpuMeshBatches_.clear();
    gpuVertexBuffers_.clear();
    if (!document_) {
        gpuMeshBuffersDirty_ = false;
        return;
    }

    struct BuildBatch {
        GpuMeshBatch info;
        QVector<GpuVertex> vertices;
    };
    QMap<QString, BuildBatch> batches;
    const Vec3 lightDirection = normalized({-0.35, 0.78, 0.52});

    bool pendingIgnoreTextureAlpha = false;
    int pendingAlphaMode = 1;          // see uAlphaMode in the fragment shader
    float pendingAlphaCutoff = 0.0f;
    bool pendingDoubleSided = true;
    bool pendingVideoCamera = false;

    // Creates (or fetches) the batch for a key and refreshes its draw state.
    // Callers that emit many triangles with the same material hold on to the
    // returned reference instead of paying a string key lookup per triangle.
    auto prepareBatch = [&](const QString &key, const QString &instanceId,
                            const QString &texturePath, float materialAlpha,
                            bool wheelGeometry, bool cabTriangle,
                            bool submeshBackmesh = false) -> BuildBatch & {
        BuildBatch &batch = batches[key];
        batch.info.instanceId = instanceId;
        batch.info.texturePath = texturePath;
        batch.info.materialAlpha = materialAlpha;
        batch.info.wheelGeometry = wheelGeometry;
        batch.info.cabTriangle = cabTriangle;
        batch.info.submeshTexture = cabTriangle && key.startsWith(QStringLiteral("cab:textured:"));
        batch.info.submeshBackmesh = batch.info.submeshTexture && submeshBackmesh;
        batch.info.ignoreTextureAlpha = pendingIgnoreTextureAlpha;
        batch.info.alphaMode = pendingAlphaMode;
        batch.info.alphaCutoff = pendingAlphaCutoff;
        batch.info.doubleSided = pendingDoubleSided;
        batch.info.videoCamera = pendingVideoCamera;
        return batch;
    };

    auto appendVertices = [&](BuildBatch &batch, const QColor &baseColor,
                              const Vec3 &a, const Vec3 &b, const Vec3 &c,
                              const QPointF &uvA, const QPointF &uvB, const QPointF &uvC) {
        const Vec3 normal = normalized(cross(subtract(b, a), subtract(c, a)));
        const double lighting = 0.30 + 0.70 * std::abs(dot(normal, lightDirection));
        const float red = static_cast<float>(std::clamp(baseColor.redF() * lighting, 0.0, 1.0));
        const float green = static_cast<float>(std::clamp(baseColor.greenF() * lighting, 0.0, 1.0));
        const float blue = static_cast<float>(std::clamp(baseColor.blueF() * lighting, 0.0, 1.0));
        const float alpha = static_cast<float>(baseColor.alphaF());
        const auto pack = [&](const Vec3 &position, const QPointF &uv) {
            return GpuVertex{static_cast<float>(position.x), static_cast<float>(position.y),
                             static_cast<float>(position.z), static_cast<float>(uv.x()),
                             static_cast<float>(uv.y()), red, green, blue, alpha};
        };
        batch.vertices.push_back(pack(a, uvA));
        batch.vertices.push_back(pack(b, uvB));
        batch.vertices.push_back(pack(c, uvC));
    };

    auto appendTriangle = [&](const QString &key, const QString &instanceId,
                              const QString &texturePath, float materialAlpha,
                              bool wheelGeometry, bool cabTriangle, const QColor &baseColor,
                              const Vec3 &a, const Vec3 &b, const Vec3 &c,
                              const QPointF &uvA = QPointF(),
                              const QPointF &uvB = QPointF(),
                              const QPointF &uvC = QPointF(),
                              bool submeshBackmesh = false) {
        BuildBatch &batch = prepareBatch(key, instanceId, texturePath, materialAlpha,
                                         wheelGeometry, cabTriangle, submeshBackmesh);
        appendVertices(batch, baseColor, a, b, c, uvA, uvB, uvC);
    };

    // 0 = unknown (fall back to inspecting the texture), 1 = opaque material,
    // 2 = alpha-blended material. Decided by the managedmaterials type.
    auto materialAlphaMode = [this](const QString &materialName) {
        if (materialName.isEmpty() || !document_) return 0;
        const QString type = document_->managedMaterialTypes.value(materialName.toLower());
        if (type.isEmpty()) return 0;
        return type.contains(QStringLiteral("transparent")) ? 2 : 1;
    };

    // Script-declared render state (cull_hardware, alpha_rejection) per material,
    // looked up once per rebuild instead of once per mesh instance.
    QHash<QString, MaterialRenderState> renderStateCache;
    auto scriptRenderState = [&](const QString &materialName, const QString &meshPath) {
        const QString key = materialName.toLower();
        const auto cached = renderStateCache.constFind(key);
        if (cached != renderStateCache.cend()) return cached.value();
        const MaterialRenderState state = MeshAssetLoader::resolveMaterialRenderState(
            materialName, meshPath, meshSearchPaths_);
        renderStateCache.insert(key, state);
        return state;
    };

    auto textureContainsTransparency = [](const QString &path) {
        return textureImageHasTransparency(path);
    };

    for (const MeshInstance &instance : document_->meshes) {
        if (!meshTransformError(instance).isEmpty()) continue;
        const QString path = meshResolvedPaths_.value(instance.id);
        const auto geometryIt = meshGeometryCache_.constFind(path);
        if (path.isEmpty() || geometryIt == meshGeometryCache_.cend() || !geometryIt->loaded) continue;
        const MeshGeometry &geometry = geometryIt.value();

        QVector<Vec3> worldPositions;
        const auto cachedWorld = meshWorldPositionCache_.constFind(instance.id);
        if (cachedWorld != meshWorldPositionCache_.cend()
            && cachedWorld->size() == geometry.vertices.size()) {
            worldPositions = cachedWorld.value();
        } else {
            worldPositions.reserve(geometry.vertices.size());
            for (const MeshVertex &vertex : geometry.vertices)
                worldPositions.push_back(transformMeshVertex(instance, vertex.position, geometry));
            meshWorldPositionCache_.insert(instance.id, worldPositions);
        }

        // A mirroring transform (negative determinant) reverses triangle winding.
        // Restore the outward-facing order so single-sided materials cull the
        // right side.
        const Vec3 basisOrigin = transformMeshVertex(instance, Vec3{0.0, 0.0, 0.0}, geometry);
        const Vec3 basisX = subtract(transformMeshVertex(instance, Vec3{1.0, 0.0, 0.0}, geometry), basisOrigin);
        const Vec3 basisY = subtract(transformMeshVertex(instance, Vec3{0.0, 1.0, 0.0}, geometry), basisOrigin);
        const Vec3 basisZ = subtract(transformMeshVertex(instance, Vec3{0.0, 0.0, 1.0}, geometry), basisOrigin);
        const bool mirroredTransform = dot(cross(basisX, basisY), basisZ) < 0.0;

        const QString managedOverride = meshResolvedMaterialTextures_.value(instance.id);
        // One batch lookup per (instance, material) instead of per triangle.
        struct FaceBatch {
            BuildBatch *batch = nullptr;
            QColor diffuse;
        };
        QVector<FaceBatch> faceBatches(geometry.materials.size() + 1);
        for (const MeshFace &face : geometry.faces) {
            if (face.a < 0 || face.b < 0 || face.c < 0
                || face.a >= worldPositions.size() || face.b >= worldPositions.size()
                || face.c >= worldPositions.size()) continue;

            const int slot = (face.materialIndex >= 0 && face.materialIndex < geometry.materials.size())
                ? face.materialIndex + 1 : 0;
            FaceBatch &faceBatch = faceBatches[slot];
            if (!faceBatch.batch) {
                MeshMaterial material;
                if (slot > 0) material = geometry.materials.at(slot - 1);
                if (!managedOverride.isEmpty()) material.texturePath = managedOverride;
                const QString alphaMaterialName = !instance.materialName.isEmpty()
                    ? instance.materialName : material.name;
                const QString lowerMaterialName = alphaMaterialName.toLower();
                const QString managedType = document_->managedMaterialTypes.value(lowerMaterialName);
                const bool textureHasAlpha = textureContainsTransparency(material.texturePath);

                // Alpha handling follows RoR: a managed *_transparent material is
                // blended, every other managed type ignores texture alpha. A
                // script material uses alpha_rejection when it declares one;
                // otherwise a texture that mixes solid and see-through texels is
                // drawn in two passes (solid first, translucent after).
                int alphaMode = 0;
                float alphaCutoff = 0.0f;
                bool doubleSided = true;
                if (!managedType.isEmpty()) {
                    alphaMode = (managedType.contains(QStringLiteral("transparent")) && textureHasAlpha) ? 1 : 0;
                    doubleSided = document_->managedMaterialDoubleSided.value(lowerMaterialName, false);
                } else {
                    const MaterialRenderState state = scriptRenderState(alphaMaterialName, geometry.path);
                    if (state.known) {
                        doubleSided = state.doubleSided;
                        if (state.alphaCutoff > 0.0f) {
                            alphaMode = textureHasAlpha ? 2 : 0;
                            alphaCutoff = state.alphaCutoff;
                        } else {
                            alphaMode = textureHasAlpha ? 3 : 0;
                        }
                    } else {
                        alphaMode = textureHasAlpha ? 3 : 0;
                    }
                }
                float batchAlpha = static_cast<float>(material.diffuse.alphaF());
                // A fully blended material belongs in the sorted transparent pass.
                if (alphaMode == 1 && batchAlpha >= 0.999f) batchAlpha = 0.998f;
                pendingIgnoreTextureAlpha = alphaMode == 0;
                pendingAlphaMode = alphaMode;
                pendingAlphaCutoff = alphaCutoff;
                pendingDoubleSided = doubleSided;
                pendingVideoCamera = document_->videoCameraMaterials.contains(lowerMaterialName);
                const QString key = QStringLiteral("mesh:") + instance.id + QChar(0x1f) + QString::number(slot - 1);
                faceBatch.batch = &prepareBatch(key, instance.id, material.texturePath, batchAlpha, false, false);
                faceBatch.diffuse = material.diffuse;
                pendingIgnoreTextureAlpha = false;
                pendingAlphaMode = 1;
                pendingAlphaCutoff = 0.0f;
                pendingDoubleSided = true;
                pendingVideoCamera = false;
            }
            const int second = mirroredTransform ? face.c : face.b;
            const int third = mirroredTransform ? face.b : face.c;
            appendVertices(*faceBatch.batch, faceBatch.diffuse, worldPositions.at(face.a),
                           worldPositions.at(second), worldPositions.at(third),
                           geometry.vertices.at(face.a).uv, geometry.vertices.at(second).uv,
                           geometry.vertices.at(third).uv);
        }
    }

    // Render the cab triangles in the same depth buffer as the imported meshes and
    // wheels. Keeping them as transparent GPU triangles prevents the painter layer
    // from being unconditionally drawn underneath/over the wheel geometry.
    if (showCabTriangles_ || showSubmeshTextures_) {
        pendingIgnoreTextureAlpha = false;
        pendingAlphaMode = 1;
        for (qsizetype i = 0; i < document_->triangles.size(); ++i) {
            const Triangle &triangle = document_->triangles.at(i);
            const Node *a = document_->findNode(triangle.nodeA);
            const Node *b = document_->findNode(triangle.nodeB);
            const Node *c = document_->findNode(triangle.nodeC);
            if (!a || !b || !c) continue;
            const QStringList options = triangle.options.split(QLatin1Char(','), Qt::SkipEmptyParts);
            const bool contact = std::any_of(options.cbegin(), options.cend(), [](const QString &option) {
                return option.trimmed().compare(QStringLiteral("c"), Qt::CaseInsensitive) == 0;
            });
            bool hasTextureCoordinates = false;
            QPointF uvA;
            QPointF uvB;
            QPointF uvC;
            if (!submeshTexturePath_.isEmpty() && triangle.submeshIndex >= 0
                && triangle.submeshIndex < document_->submeshes.size()) {
                const CabSubmesh &submesh = document_->submeshes.at(triangle.submeshIndex);
                const QPointF *foundA = findCabUv(submesh, triangle.nodeA);
                const QPointF *foundB = findCabUv(submesh, triangle.nodeB);
                const QPointF *foundC = findCabUv(submesh, triangle.nodeC);
                if (foundA && foundB && foundC) {
                    uvA = *foundA;
                    uvB = *foundB;
                    uvC = *foundC;
                    hasTextureCoordinates = true;
                }
            }

            if (hasTextureCoordinates && showSubmeshTextures_) {
                const bool alphaAtlas = textureContainsTransparency(submeshTexturePath_);
                // Solid texels are drawn in the opaque pass (they write depth) and only
                // the see-through texels are blended afterwards. Sorting thousands of
                // single triangles back to front made the submesh flicker and vanish
                // at some camera angles.
                const float alpha = 1.0f;
                pendingAlphaMode = alphaAtlas ? 3 : 1;
                const QString batchKey = QStringLiteral("cab:textured:%1:").arg(triangle.submeshIndex);
                const QString key = batchKey + submeshTexturePath_;
                const bool backmesh = document_->submeshes.at(triangle.submeshIndex).backmesh;
                appendTriangle(key, QStringLiteral("__cab_textured"), submeshTexturePath_, alpha,
                               false, true, QColor(Qt::white),
                               a->position, b->position, c->position, uvA, uvB, uvC, backmesh);
            } else if (showCabTriangles_) {
                const QColor color = contact ? QColor(66, 135, 164, 76) : QColor(83, 102, 128, 42);
                const float alpha = static_cast<float>(color.alphaF());
                const QString key = contact ? QStringLiteral("cab:contact") : QStringLiteral("cab:standard");
                const QString instanceId = contact ? QStringLiteral("__cab_contact") : QStringLiteral("__cab_standard");
                appendTriangle(key, instanceId, {}, alpha, false, true, color,
                               a->position, b->position, c->position);
            }
        }
    }

    // Generate procedural wheels as real 3D triangles rather than screen-space
    // QPainter polygons. They now participate in depth testing against the cab,
    // imported meshes, and one another.
    if (showWheels_) {
        // Wheels are drawn only with what the game would draw: the face and band
        // textures of wheels/wheels2 (from the truck, its material scripts or the
        // game's own textures) and the wheel meshes of the mesh pipeline. A wheel
        // without any of those is shown as nodes and beams by drawWheelSkeletons().
        for (const Wheel &wheel : document_->wheels) {
            if (!wheelDrawnSolid(wheel)) continue;
            if (wheel.section != QStringLiteral("wheels") && wheel.section != QStringLiteral("wheels2")) continue;
            const Node *nodeA = document_->findNode(wheel.nodeA);
            const Node *nodeB = document_->findNode(wheel.nodeB);
            if (!nodeA || !nodeB) continue;
            const QString tireTexture = wheelMaterialTextures_.value(wheel.sourceLine);
            const QString faceTexture = wheelFaceTextures_.value(wheel.sourceLine);
            if (tireTexture.isEmpty() && faceTexture.isEmpty()) continue;
            // The row order of the radii is not trusted: the larger one is the tire.
            const double outerRadius = std::max({wheel.tireRadius, wheel.rimRadius, 0.01});
            const Vec3 axis = normalized(subtract(nodeB->position, nodeA->position));
            if (std::abs(axis.x) + std::abs(axis.y) + std::abs(axis.z) < 0.5) continue;
            const Vec3 reference = std::abs(axis.y) < 0.88 ? Vec3{0.0, 1.0, 0.0} : Vec3{0.0, 0.0, 1.0};
            const Vec3 u = normalized(cross(axis, reference));
            const Vec3 v = normalized(cross(axis, u));
            const int segments = std::clamp(wheel.rays, 16, 64);
            const QString tireKey = QStringLiteral("wheel-tire:%1").arg(wheel.sourceLine, 9, 10, QLatin1Char('0'));
            const QString faceKey = QStringLiteral("wheel-face:%1").arg(wheel.sourceLine, 9, 10, QLatin1Char('0'));
            const QString wheelId = QStringLiteral("__procedural_wheel_%1").arg(wheel.sourceLine);
            const int tireAlphaMode = materialAlphaMode(wheel.materialName);
            const float tireBatchAlpha = (tireAlphaMode != 1 && textureContainsTransparency(tireTexture)) ? 0.998f : 1.0f;
            const QColor white(255, 255, 255);

            QVector<Vec3> outerA(segments), outerB(segments);
            for (int i = 0; i < segments; ++i) {
                const double angle = (2.0 * std::numbers::pi * i) / segments;
                const Vec3 radial = add(scale(u, std::cos(angle)), scale(v, std::sin(angle)));
                outerA[i] = add(nodeA->position, scale(radial, outerRadius));
                outerB[i] = add(nodeB->position, scale(radial, outerRadius));
            }

            if (!tireTexture.isEmpty()) {
                pendingIgnoreTextureAlpha = tireAlphaMode == 1;
                pendingAlphaMode = 1;
                for (int i = 0; i < segments; ++i) {
                    const int next = (i + 1) % segments;
                    const double u0 = static_cast<double>(i) / segments;
                    const double u1 = static_cast<double>(i + 1) / segments;
                    appendTriangle(tireKey, wheelId, tireTexture, tireBatchAlpha, true, false, white,
                                   outerA[i], outerA[next], outerB[next],
                                   QPointF(u0, 0.05), QPointF(u1, 0.05), QPointF(u1, 0.95));
                    appendTriangle(tireKey, wheelId, tireTexture, tireBatchAlpha, true, false, white,
                                   outerA[i], outerB[next], outerB[i],
                                   QPointF(u0, 0.05), QPointF(u1, 0.95), QPointF(u0, 0.95));
                }
            }

            if (!faceTexture.isEmpty()) {
                // The face texture is a picture of the whole wheel side (rim and
                // sidewall) mapped as a disc; the second side is mirrored so the
                // picture reads correctly from outside.
                pendingIgnoreTextureAlpha = true;
                pendingAlphaMode = 0;
                const QPointF center(0.5, 0.5);
                for (int i = 0; i < segments; ++i) {
                    const int next = (i + 1) % segments;
                    const double a0 = (2.0 * std::numbers::pi * i) / segments;
                    const double a1 = (2.0 * std::numbers::pi * (i + 1)) / segments;
                    appendTriangle(faceKey, wheelId, faceTexture, 1.0f, true, false, white,
                                   nodeA->position, outerA[i], outerA[next], center,
                                   QPointF(0.5 + 0.5 * std::cos(a0), 0.5 + 0.5 * std::sin(a0)),
                                   QPointF(0.5 + 0.5 * std::cos(a1), 0.5 + 0.5 * std::sin(a1)));
                    appendTriangle(faceKey, wheelId, faceTexture, 1.0f, true, false, white,
                                   nodeB->position, outerB[i], outerB[next], center,
                                   QPointF(0.5 - 0.5 * std::cos(a0), 0.5 + 0.5 * std::sin(a0)),
                                   QPointF(0.5 - 0.5 * std::cos(a1), 0.5 + 0.5 * std::sin(a1)));
                }
            }
            pendingIgnoreTextureAlpha = false;
            pendingAlphaMode = 1;
        }
    }

    // Calculate a sorting center for transparent objects. Unlike the previous
    // material-key iteration order, this makes translucent panes behind wheels
    // draw before nearer panes, while the depth test still rejects hidden faces.
    for (auto it = batches.begin(); it != batches.end(); ++it) {
        const QVector<GpuVertex> &vertices = it->vertices;
        if (vertices.isEmpty()) continue;
        Vec3 sum{};
        for (const GpuVertex &vertex : vertices) {
            sum.x += vertex.x;
            sum.y += vertex.y;
            sum.z += vertex.z;
        }
        it->info.sortCenter = scale(sum, 1.0 / vertices.size());
    }

    // OpenGL draws the full triangle stream. Chunks exist only to stay below the
    // int-sized QOpenGLBuffer::allocate API; every chunk boundary is triangle-aligned.
    constexpr qsizetype maxVerticesPerBuffer = 3'000'000;
    qsizetype totalVertices = 0;
    for (auto it = batches.cbegin(); it != batches.cend(); ++it)
        totalVertices += it->vertices.size();

    QVector<GpuVertex> chunk;
    chunk.reserve(static_cast<qsizetype>(std::min(maxVerticesPerBuffer, totalVertices)));
    auto flushChunk = [&]() -> bool {
        if (chunk.isEmpty()) return true;
        const qint64 byteCount = static_cast<qint64>(chunk.size()) * static_cast<qint64>(sizeof(GpuVertex));
        if (byteCount > INT_MAX) {
            qWarning() << "Internal GPU mesh chunk exceeded the OpenGL buffer allocation size.";
            return false;
        }
        auto buffer = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
        if (!buffer->create() || !buffer->bind()) {
            qWarning() << "Could not create or bind a mesh vertex buffer; using the CPU fallback renderer.";
            return false;
        }
        buffer->allocate(chunk.constData(), static_cast<int>(byteCount));
        buffer->release();
        gpuVertexBuffers_.push_back(std::move(buffer));
        chunk.clear();
        return true;
    };

    for (auto it = batches.cbegin(); it != batches.cend(); ++it) {
        const QVector<GpuVertex> &source = it->vertices;
        qsizetype offset = 0;
        while (offset < source.size()) {
            const qsizetype available = maxVerticesPerBuffer - chunk.size();
            qsizetype count = std::min(available, source.size() - offset);
            count -= count % 3;
            if (count <= 0) {
                if (!flushChunk()) {
                    gpuMeshBatches_.clear();
                    gpuVertexBuffers_.clear();
                    gpuMeshBuffersDirty_ = false;
                    return;
                }
                continue;
            }

            GpuMeshBatch part = it->info;
            part.bufferIndex = static_cast<int>(gpuVertexBuffers_.size());
            part.firstVertex = static_cast<int>(chunk.size());
            part.vertexCount = static_cast<int>(count);
            gpuMeshBatches_.push_back(part);
            for (qsizetype i = 0; i < count; ++i) chunk.push_back(source.at(offset + i));
            offset += count;

            if (chunk.size() >= maxVerticesPerBuffer && !flushChunk()) {
                gpuMeshBatches_.clear();
                gpuVertexBuffers_.clear();
                gpuMeshBuffersDirty_ = false;
                return;
            }
        }
    }

    if (!flushChunk()) {
        gpuMeshBatches_.clear();
        gpuVertexBuffers_.clear();
    }
    gpuMeshBuffersDirty_ = false;
}

void Viewport3D::drawGpuMeshInstances()
{
    if (!gpuPipelineReady_ || !glFunctions_ || !document_) return;

    if (gpuTextureCacheDirty_) {
        for (auto it = gpuTextureIds_.cbegin(); it != gpuTextureIds_.cend(); ++it) {
            const GLuint texture = static_cast<GLuint>(it.value());
            if (texture != 0) glFunctions_->glDeleteTextures(1, &texture);
        }
        gpuTextureIds_.clear();
        gpuTextureCacheDirty_ = false;
    }
    if (gpuMeshBuffersDirty_) rebuildGpuMeshBuffers();
    if (gpuMeshBatches_.isEmpty()) return;

    glFunctions_->glViewport(0, 0,
        static_cast<GLsizei>(width() * devicePixelRatioF()),
        static_cast<GLsizei>(height() * devicePixelRatioF()));
    gpuProgram_.bind();
    setGpuCameraUniforms();
    gpuProgram_.setUniformValue("uTexture", 0);
    glFunctions_->glEnable(GL_DEPTH_TEST);
    glFunctions_->glDepthFunc(GL_LEQUAL);
    glFunctions_->glEnable(GL_BLEND);
    glFunctions_->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glFunctions_->glDisable(GL_CULL_FACE);

    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const Vec3 toCamera{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
    auto isVisible = [this](const GpuMeshBatch &batch) {
        if (batch.wheelGeometry) return showWheels_;
        if (batch.cabTriangle) return batch.submeshTexture ? showSubmeshTextures_ : showCabTriangles_;
        return showMeshes_ && globalMeshOpacity_ > 0.0
            && meshVisibility_.value(batch.instanceId, true)
            && meshOpacity_.value(batch.instanceId, 100) > 0;
    };
    auto batchOpacity = [this](const GpuMeshBatch &batch) {
        if (batch.wheelGeometry || batch.cabTriangle) return 1.0;
        return (globalMeshOpacity_ / 100.0)
            * (meshOpacity_.value(batch.instanceId, 100) / 100.0);
    };

    // Which shader alpha mode a batch uses in a pass, or -1 when it is not drawn
    // there. Mixed textures (mode 3) draw their solid texels in the opaque pass
    // and their translucent texels in the transparent pass.
    auto passAlphaMode = [](const GpuMeshBatch &batch, double opacity, bool transparentPass) {
        const bool faded = batch.materialAlpha * opacity < 0.999;
        const int mode = batch.ignoreTextureAlpha ? 0 : batch.alphaMode;
        switch (mode) {
        case 3:
            if (faded) return transparentPass ? 1 : -1;
            return transparentPass ? 4 : 3;
        case 2: return faded == transparentPass ? 2 : -1;
        case 0: return faded == transparentPass ? 0 : -1;
        default: return faded == transparentPass ? 1 : -1;
        }
    };

    // Opaque geometry writes depth first. Transparent surfaces are sorted back to
    // front by their world-space centers instead of being drawn in material-key
    // order, which previously caused glass and overlapping wheel meshes to flicker
    // or appear in front of geometry that was actually nearer to the camera.
    for (int pass = 0; pass < 2; ++pass) {
        const bool transparentPass = pass == 1;
        glFunctions_->glDepthMask(transparentPass ? GL_FALSE : GL_TRUE);
        QVector<int> order;
        order.reserve(gpuMeshBatches_.size());
        for (int i = 0; i < gpuMeshBatches_.size(); ++i) {
            const GpuMeshBatch &batch = gpuMeshBatches_.at(i);
            if (!isVisible(batch) || batch.vertexCount <= 0) continue;
            const double opacity = batchOpacity(batch);
            if (opacity <= 0.001) continue;
            if (passAlphaMode(batch, opacity, transparentPass) >= 0) order.push_back(i);
        }
        if (transparentPass) {
            std::sort(order.begin(), order.end(), [this, &toCamera](int left, int right) {
                const Vec3 leftRelative = subtract(gpuMeshBatches_.at(left).sortCenter, target_);
                const Vec3 rightRelative = subtract(gpuMeshBatches_.at(right).sortCenter, target_);
                const double leftDepth = distance_ - dot(leftRelative, toCamera);
                const double rightDepth = distance_ - dot(rightRelative, toCamera);
                return leftDepth > rightDepth;
            });
        }

        int boundBufferIndex = -1;
        for (const int batchIndex : order) {
            const GpuMeshBatch &batch = gpuMeshBatches_.at(batchIndex);
            if (batch.bufferIndex < 0 || static_cast<std::size_t>(batch.bufferIndex) >= gpuVertexBuffers_.size()) continue;
            const double opacity = batchOpacity(batch);
            if (boundBufferIndex != batch.bufferIndex) {
                if (boundBufferIndex >= 0) gpuVertexBuffers_[static_cast<std::size_t>(boundBufferIndex)]->release();
                boundBufferIndex = batch.bufferIndex;
                gpuVertexBuffers_[static_cast<std::size_t>(boundBufferIndex)]->bind();
                configureGpuVertexAttributes();
            }

            // RoR submeshes render only their front side with the atlas. A
            // backmesh additionally renders the reverse side as solid black.
            // Other OGRE meshes retain their existing two-sided rendering.
            gpuProgram_.setUniformValue("uBackShade", 1.0f);
            if (batch.submeshTexture) {
                // Front faces first. When the surface is shown two-sided the back
                // faces are drawn in a second pass with a larger depth bias, so a
                // front face always wins where both sit on the same plane (that
                // used to be Z-fighting between the outer and the inner side).
                glFunctions_->glEnable(GL_CULL_FACE);
                glFunctions_->glFrontFace(GL_CCW);
                glFunctions_->glCullFace(GL_BACK);
                // A cab/submesh is a softbody collision surface and can sit almost
                // coplanar with a flexbody mesh. Bias only this surface slightly
                // away from the camera so the real imported mesh wins depth ties,
                // while submesh fragments still remain occluded by nearer meshes.
                glFunctions_->glEnable(GL_POLYGON_OFFSET_FILL);
                glFunctions_->glPolygonOffset(1.0f, 2.0f);
            } else if (!batch.doubleSided && !batch.wheelGeometry && !batch.cabTriangle) {
                // Materials that RoR renders single sided cull their back faces.
                glFunctions_->glEnable(GL_CULL_FACE);
                glFunctions_->glFrontFace(GL_CCW);
                glFunctions_->glCullFace(GL_BACK);
                glFunctions_->glDisable(GL_POLYGON_OFFSET_FILL);
            } else {
                glFunctions_->glDisable(GL_CULL_FACE);
                glFunctions_->glDisable(GL_POLYGON_OFFSET_FILL);
            }

            // Truck .truck UVs are consumed in source image-space order. Imported
            // OGRE mesh UVs use the normal flipped upload path instead.
            const unsigned int textureId = uploadGpuTexture(batch.texturePath, !batch.submeshTexture);
            gpuProgram_.setUniformValue("uUseTexture", textureId != 0 ? 1 : 0);
            gpuProgram_.setUniformValue("uForceBlack", 0);
            gpuProgram_.setUniformValue("uAlphaMode", passAlphaMode(batch, opacity, transparentPass));
            gpuProgram_.setUniformValue("uAlphaCutoff", batch.alphaCutoff);
            gpuProgram_.setUniformValue("uMirror", batch.videoCamera ? 1 : 0);
            gpuProgram_.setUniformValue("uOpacity", static_cast<float>(opacity));
            glFunctions_->glActiveTexture(GL_TEXTURE0);
            glFunctions_->glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textureId));
            glFunctions_->glDrawArrays(GL_TRIANGLES, batch.firstVertex, batch.vertexCount);

            if (batch.submeshTexture && submeshDoubleSided_) {
                glFunctions_->glCullFace(GL_FRONT);
                glFunctions_->glPolygonOffset(4.0f, 8.0f);
                gpuProgram_.setUniformValue("uBackShade", batch.submeshBackmesh ? 0.0f : 0.6f);
                glFunctions_->glDrawArrays(GL_TRIANGLES, batch.firstVertex, batch.vertexCount);
                gpuProgram_.setUniformValue("uBackShade", 1.0f);
            } else if (batch.submeshTexture && batch.submeshBackmesh) {
                glFunctions_->glCullFace(GL_FRONT);
                gpuProgram_.setUniformValue("uUseTexture", 0);
                gpuProgram_.setUniformValue("uForceBlack", 1);
                glFunctions_->glDrawArrays(GL_TRIANGLES, batch.firstVertex, batch.vertexCount);
                gpuProgram_.setUniformValue("uForceBlack", 0);
            }
            glFunctions_->glDisable(GL_CULL_FACE);
            glFunctions_->glDisable(GL_POLYGON_OFFSET_FILL);
            gpuProgram_.setUniformValue("uBackShade", 1.0f);
        }
        if (boundBufferIndex >= 0) {
            gpuVertexBuffers_[static_cast<std::size_t>(boundBufferIndex)]->release();
            glFunctions_->glDisableVertexAttribArray(0);
            glFunctions_->glDisableVertexAttribArray(1);
            glFunctions_->glDisableVertexAttribArray(2);
        }
    }

    glFunctions_->glDepthMask(GL_TRUE);
    glFunctions_->glDisable(GL_CULL_FACE);
    glFunctions_->glDisable(GL_POLYGON_OFFSET_FILL);
    glFunctions_->glBindTexture(GL_TEXTURE_2D, 0);
    // The beam pass shares this program; do not leak per-batch mode switches.
    gpuProgram_.setUniformValue("uMirror", 0);
    gpuProgram_.setUniformValue("uAlphaMode", 1);
    gpuProgram_.release();
}

void Viewport3D::drawMeshLabels(QPainter &painter)
{
    if (!document_ || !showMeshLabels_ || globalMeshOpacity_ <= 0) return;
    painter.save();
    painter.setFont(viewportFont(QStringLiteral("sans-serif"), 8, QFont::DemiBold));
    const QFontMetricsF metrics(painter.font());
    for (const MeshInstance &instance : document_->meshes) {
        if (!showMeshes_ || !meshVisibility_.value(instance.id, true)) continue;
        if (!meshTransformError(instance).isEmpty()) continue;
        const double opacity = (globalMeshOpacity_ / 100.0)
            * (meshOpacity_.value(instance.id, 100) / 100.0);
        if (opacity <= 0.001) continue;
        const QString path = meshResolvedPaths_.value(instance.id);
        const auto geometry = meshGeometryCache_.constFind(path);
        if (path.isEmpty() || geometry == meshGeometryCache_.cend() || !geometry->loaded) continue;
        const Vec3 localCenter{
            (geometry->boundsMinimum.x + geometry->boundsMaximum.x) * 0.5,
            (geometry->boundsMinimum.y + geometry->boundsMaximum.y) * 0.5,
            (geometry->boundsMinimum.z + geometry->boundsMaximum.z) * 0.5
        };
        const ProjectedPoint point = project(transformMeshVertex(instance, localCenter, geometry.value()));
        if (!point.visible) continue;
        QString label = QFileInfo(instance.assetName).fileName();
        if (label.isEmpty()) label = instance.assetName;
        const QRectF textRect(point.screen.x() + 6.0, point.screen.y() - metrics.height() - 2.0,
                              metrics.horizontalAdvance(label) + 8.0, metrics.height() + 4.0);
        painter.setOpacity(std::clamp(opacity, 0.0, 1.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(10, 14, 20, 190));
        painter.drawRoundedRect(textRect, 3.0, 3.0);
        painter.setPen(QColor(255, 219, 105));
        painter.setBrush(Qt::NoBrush);
        painter.drawText(textRect.adjusted(4.0, 1.0, -4.0, -1.0),
                         Qt::AlignVCenter | Qt::AlignLeft, label);
    }
    painter.restore();
}

void Viewport3D::drawGpuBeams()
{
    if (!gpuPipelineReady_ || !glFunctions_ || !document_ || !showBeams_) return;

    QHash<int, QVector<GpuVertex>> regularByWidth; // key: line width in tenths of a pixel
    QVector<GpuVertex> selected;
    const auto makeVertex = [](const Vec3 &p, const QColor &color) {
        return GpuVertex{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z),
                         0.0f, 0.0f, static_cast<float>(color.redF()), static_cast<float>(color.greenF()),
                         static_cast<float>(color.blueF()), static_cast<float>(color.alphaF())};
    };
    auto appendSegment = [&makeVertex](QVector<GpuVertex> &out, const Vec3 &a, const Vec3 &b, const QColor &color) {
        out.push_back(makeVertex(a, color));
        out.push_back(makeVertex(b, color));
    };

    for (const Link &link : document_->links) {
        if (!isLinkVisible(link)) continue;
        const Node *nodeA = document_->findNode(link.nodeA);
        const Node *nodeB = document_->findNode(link.nodeB);
        if (!nodeA || !nodeB) continue;

        // Invisible beams are still useful structural references in the editor.
        // Render them as a continuous, muted blue instead of warning-red dashes.
        const QString styleKey = link.isInvisible() ? QStringLiteral("invisible") : link.section;
        QColor color = appearance_.beamColors.value(styleKey,
            link.isInvisible() ? QColor(130, 177, 218, 205) : linkColor(link.section));
        if (breakMapEnabled_) {
            color = breakableLinkKeys_.contains(linkKey(link.nodeA, link.nodeB))
                ? QColor(255, 112, 66, 245) : QColor(88, 104, 128, 150);
        }
        color.setAlphaF(std::clamp(color.alphaF() * appearance_.beamOpacity, 0.0, 1.0));
        const double width = appearance_.beamWidths.value(styleKey, 1.5 * appearance_.beamWidth);
        const int widthKey = static_cast<int>(std::lround(std::clamp(width, 0.5, 14.0) * 10.0));
        appendSegment(regularByWidth[widthKey], nodeA->position, nodeB->position, color);
        if (isLinkSelected(link)) {
            appendSegment(selected, nodeA->position, nodeB->position,
                          appearance_.beamColors.value(QStringLiteral("selected"), QColor(255, 235, 92, 245)));
        }
    }

    if (regularByWidth.isEmpty() && selected.isEmpty()) return;
    glFunctions_->glViewport(0, 0,
        static_cast<GLsizei>(width() * devicePixelRatioF()),
        static_cast<GLsizei>(height() * devicePixelRatioF()));
    gpuProgram_.bind();
    setGpuCameraUniforms();
    gpuProgram_.setUniformValue("uUseTexture", 0);
    gpuProgram_.setUniformValue("uTexture", 0);
    gpuProgram_.setUniformValue("uOpacity", 1.0f);
    gpuBeamVertexBuffer_.bind();
    configureGpuVertexAttributes();
    glFunctions_->glEnable(GL_BLEND);
    glFunctions_->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glFunctions_->glDisable(GL_DEPTH_TEST);
    glFunctions_->glDepthMask(GL_FALSE);
    glFunctions_->glLineWidth(1.5f);

    const auto drawLineBuffer = [this](const QVector<GpuVertex> &vertices) {
        if (vertices.isEmpty()) return;
        constexpr qsizetype uploadChunkVertices = 999998; // even; no line segment is split
        for (qsizetype offset = 0; offset < vertices.size(); offset += uploadChunkVertices) {
            const qsizetype count = std::min(uploadChunkVertices, vertices.size() - offset);
            const int bytes = static_cast<int>(count * static_cast<qsizetype>(sizeof(GpuVertex)));
            gpuBeamVertexBuffer_.allocate(vertices.constData() + offset, bytes);
            glFunctions_->glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(count));
        }
    };
    QList<int> widthKeys = regularByWidth.keys();
    std::sort(widthKeys.begin(), widthKeys.end());
    for (const int widthKey : widthKeys) {
        glFunctions_->glLineWidth(static_cast<float>(widthKey) / 10.0f);
        drawLineBuffer(regularByWidth.value(widthKey));
    }
    if (!selected.isEmpty()) {
        glFunctions_->glLineWidth(5.0f);
        drawLineBuffer(selected);
    }

    glFunctions_->glLineWidth(1.0f);
    glFunctions_->glDepthMask(GL_TRUE);
    glFunctions_->glEnable(GL_DEPTH_TEST);
    glFunctions_->glDisableVertexAttribArray(0);
    glFunctions_->glDisableVertexAttribArray(1);
    glFunctions_->glDisableVertexAttribArray(2);
    gpuBeamVertexBuffer_.release();
    gpuProgram_.release();
}

void Viewport3D::drawMeshInstancesFallback(QPainter &painter)
{
    if (!document_ || globalMeshOpacity_ <= 0) return;

    struct RenderFace {
        QPolygonF polygon;
        QPointF uv0;
        QPointF uv1;
        QPointF uv2;
        QString texturePath;
        QColor color;
        double depth = 0.0;
        double opacity = 1.0;
    };
    QVector<RenderFace> renderFaces;
    struct MeshLabel {
        QString text;
        QPointF position;
        double opacity = 1.0;
    };
    QVector<MeshLabel> meshLabels;
    const Vec3 lightDirection = normalized({-0.35, 0.78, 0.52});
    for (const MeshInstance &instance : document_->meshes) {
        if (!showMeshes_ || !meshVisibility_.value(instance.id, true)) continue;
        if (!meshTransformError(instance).isEmpty()) continue;
        const int instanceOpacity = meshOpacity_.value(instance.id, 100);
        const double opacity = (globalMeshOpacity_ / 100.0) * (instanceOpacity / 100.0);
        if (opacity <= 0.001) continue;

        const QString path = meshResolvedPaths_.value(instance.id);
        if (path.isEmpty()) continue;
        const auto geometryIt = meshGeometryCache_.constFind(path);
        if (geometryIt == meshGeometryCache_.cend() || !geometryIt->loaded) continue;
        const MeshGeometry &geometry = geometryIt.value();

        QVector<Vec3> worldPositions;
        const auto cachedWorld = meshWorldPositionCache_.constFind(instance.id);
        if (cachedWorld != meshWorldPositionCache_.cend()
            && cachedWorld->size() == geometry.vertices.size()) {
            worldPositions = cachedWorld.value();
        } else {
            worldPositions.reserve(geometry.vertices.size());
            for (const MeshVertex &vertex : geometry.vertices) {
                worldPositions.push_back(transformMeshVertex(instance, vertex.position, geometry));
            }
            meshWorldPositionCache_.insert(instance.id, worldPositions);
        }

        // Cache each referenced vertex once while traversing every mesh face.
        // This path is only a fallback when OpenGL shader initialization fails.
        QVector<int> projectedIndex(worldPositions.size(), -1);
        QVector<ProjectedPoint> projected;
        projected.reserve(worldPositions.size());
        const auto projectVertex = [&](int vertexIndex) -> const ProjectedPoint & {
            int &cacheIndex = projectedIndex[vertexIndex];
            if (cacheIndex < 0) {
                cacheIndex = projected.size();
                projected.push_back(project(worldPositions[vertexIndex]));
            }
            return projected[cacheIndex];
        };

        if (showMeshLabels_) {
            const Vec3 localCenter{
                (geometry.boundsMinimum.x + geometry.boundsMaximum.x) * 0.5,
                (geometry.boundsMinimum.y + geometry.boundsMaximum.y) * 0.5,
                (geometry.boundsMinimum.z + geometry.boundsMaximum.z) * 0.5
            };
            const ProjectedPoint labelPoint = project(transformMeshVertex(instance, localCenter, geometry));
            if (labelPoint.visible) {
                QString label = QFileInfo(instance.assetName).fileName();
                if (label.isEmpty()) label = instance.assetName;
                meshLabels.push_back({label, labelPoint.screen, opacity});
            }
        }

        for (qsizetype faceIndex = 0; faceIndex < geometry.faces.size(); ++faceIndex) {
            const MeshFace &face = geometry.faces.at(faceIndex);
            if (face.a < 0 || face.b < 0 || face.c < 0
                || face.a >= worldPositions.size() || face.b >= worldPositions.size() || face.c >= worldPositions.size()) continue;
            const ProjectedPoint &a = projectVertex(face.a);
            const ProjectedPoint &b = projectVertex(face.b);
            const ProjectedPoint &c = projectVertex(face.c);
            if (!a.visible || !b.visible || !c.visible) continue;

            const Vec3 normal = normalized(cross(subtract(worldPositions[face.b], worldPositions[face.a]),
                                                 subtract(worldPositions[face.c], worldPositions[face.a])));
            const double lighting = 0.30 + 0.70 * std::abs(dot(normal, lightDirection));
            MeshMaterial material;
            if (face.materialIndex >= 0 && face.materialIndex < geometry.materials.size()) {
                material = geometry.materials[face.materialIndex];
            }
            const QString managedTextureOverride = meshResolvedMaterialTextures_.value(instance.id);
            if (!managedTextureOverride.isEmpty()) material.texturePath = managedTextureOverride;
            QColor color = material.diffuse;
            color.setRedF(std::clamp(color.redF() * lighting, 0.0, 1.0));
            color.setGreenF(std::clamp(color.greenF() * lighting, 0.0, 1.0));
            color.setBlueF(std::clamp(color.blueF() * lighting, 0.0, 1.0));

            const MeshVertex &va = geometry.vertices[face.a];
            const MeshVertex &vb = geometry.vertices[face.b];
            const MeshVertex &vc = geometry.vertices[face.c];
            RenderFace draw;
            draw.polygon << a.screen << b.screen << c.screen;
            draw.uv0 = va.uv;
            draw.uv1 = vb.uv;
            draw.uv2 = vc.uv;
            draw.texturePath = material.texturePath;
            draw.color = color;
            draw.depth = (a.depth + b.depth + c.depth) / 3.0;
            draw.opacity = opacity * material.diffuse.alphaF();
            renderFaces.push_back(draw);
        }
    }

    std::sort(renderFaces.begin(), renderFaces.end(), [](const RenderFace &a, const RenderFace &b) {
        return a.depth < b.depth;
    });

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    for (const RenderFace &face : renderFaces) {
        bool textured = false;
        if (!face.texturePath.isEmpty()) {
            if (!textureCache_.contains(face.texturePath)) textureCache_.insert(face.texturePath, loadTextureImageCached(face.texturePath));
            const QImage &texture = textureCache_[face.texturePath];
            if (!texture.isNull()) {
                QPainterPath clip;
                clip.addPolygon(face.polygon);
                clip.closeSubpath();
                QTransform textureTransform;
                if (textureTransformForTriangle(face.polygon, face.uv0, face.uv1, face.uv2,
                                                texture.size(), &textureTransform)) {
                    painter.save();
                    painter.setClipPath(clip);
                    painter.setOpacity(face.opacity);
                    painter.setTransform(textureTransform, true);
                    painter.drawImage(QPointF(0.0, 0.0), texture);
                    painter.restore();
                    textured = true;
                }
            }
        }

        QColor fill = face.color;
        fill.setAlphaF(std::clamp(fill.alphaF() * face.opacity, 0.0, 1.0));
        painter.setOpacity(1.0);
        painter.setPen(Qt::NoPen);
        if (!textured) painter.setBrush(fill);
        else painter.setBrush(Qt::NoBrush);
        painter.drawPolygon(face.polygon);
    }
    if (showMeshLabels_) {
        painter.setFont(viewportFont(QStringLiteral("sans-serif"), 8, QFont::DemiBold));
        for (const MeshLabel &label : meshLabels) {
            painter.setOpacity(std::clamp(label.opacity, 0.0, 1.0));
            const QFontMetricsF metrics(painter.font());
            const QRectF textRect(label.position.x() + 6.0, label.position.y() - metrics.height() - 2.0,
                                  metrics.horizontalAdvance(label.text) + 8.0, metrics.height() + 4.0);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(10, 14, 20, 190));
            painter.drawRoundedRect(textRect, 3.0, 3.0);
            painter.setPen(QColor(255, 219, 105));
            painter.setBrush(Qt::NoBrush);
            painter.drawText(textRect.adjusted(4.0, 1.0, -4.0, -1.0),
                             Qt::AlignVCenter | Qt::AlignLeft, label.text);
        }
    }
    painter.restore();
}

void Viewport3D::drawWheels(QPainter &painter)
{
    if (!document_ || !showWheels_) return;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const Wheel &wheel : document_->wheels) {
        const Node *nodeA = document_->findNode(wheel.nodeA);
        const Node *nodeB = document_->findNode(wheel.nodeB);
        if (!nodeA || !nodeB || wheel.tireRadius <= 0.0) continue;

        const Vec3 axis = normalized(subtract(nodeB->position, nodeA->position));
        if (std::abs(axis.x) + std::abs(axis.y) + std::abs(axis.z) < 0.5) continue;
        const Vec3 reference = std::abs(axis.y) < 0.88 ? Vec3{0.0, 1.0, 0.0} : Vec3{0.0, 0.0, 1.0};
        const Vec3 u = normalized(cross(axis, reference));
        const Vec3 v = normalized(cross(axis, u));
        const int segments = std::clamp(wheel.rays, 8, 48);

        QPolygonF sideA;
        QPolygonF sideB;
        sideA.reserve(segments);
        sideB.reserve(segments);
        QVector<QPointF> outerA;
        QVector<QPointF> outerB;
        QVector<QPointF> rimA;
        QVector<QPointF> rimB;
        outerA.reserve(segments);
        outerB.reserve(segments);
        rimA.reserve(segments);
        rimB.reserve(segments);

        const double rimRadius = std::clamp(wheel.rimRadius, wheel.tireRadius * 0.15, wheel.tireRadius * 0.94);
        for (int i = 0; i < segments; ++i) {
            const double angle = (2.0 * std::numbers::pi * i) / segments;
            const Vec3 radial = add(scale(u, std::cos(angle)), scale(v, std::sin(angle)));
            const ProjectedPoint a = project(add(nodeA->position, scale(radial, wheel.tireRadius)));
            const ProjectedPoint b = project(add(nodeB->position, scale(radial, wheel.tireRadius)));
            const ProjectedPoint ra = project(add(nodeA->position, scale(radial, rimRadius)));
            const ProjectedPoint rb = project(add(nodeB->position, scale(radial, rimRadius)));
            if (!a.visible || !b.visible || !ra.visible || !rb.visible) {
                sideA.clear(); sideB.clear(); outerA.clear(); outerB.clear(); rimA.clear(); rimB.clear();
                break;
            }
            sideA << a.screen;
            sideB << b.screen;
            outerA.push_back(a.screen);
            outerB.push_back(b.screen);
            rimA.push_back(ra.screen);
            rimB.push_back(rb.screen);
        }
        if (outerA.size() < 3 || outerB.size() < 3) continue;

        const bool meshStyle = wheel.section == QStringLiteral("meshwheels")
                            || wheel.section == QStringLiteral("meshwheels2")
                            || wheel.section == QStringLiteral("flexbodywheels");
        const bool externalRim = hasLoadedWheelMesh(wheel.sourceLine, 2);
        QColor tireFill = meshStyle ? QColor(33, 41, 49, 210) : QColor(29, 34, 41, 215);
        QColor tireEdge = meshStyle ? QColor(137, 166, 188, 230) : QColor(106, 119, 137, 230);
        QPen tirePen(tireEdge, 1.25);
        // Always draw a procedural tire as a preview fallback. RoR flexbody tire
        // meshes can depend on game-side deformation and may not be visible in a
        // static editor preview; the imported tire is drawn over this fallback.
        painter.setPen(tirePen);
        painter.setBrush(tireFill);
        painter.drawPolygon(sideA);
        painter.drawPolygon(sideB);

        QImage tireTexture;
        const QString tireTexturePath = wheelMaterialTextures_.value(wheel.sourceLine);
        if (!tireTexturePath.isEmpty()) {
            if (!textureCache_.contains(tireTexturePath)) {
                textureCache_.insert(tireTexturePath, loadTextureImageCached(tireTexturePath));
            }
            tireTexture = textureCache_.value(tireTexturePath);
        }
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < segments; ++i) {
            const int next = (i + 1) % segments;
            QPolygonF band;
            band << outerA[i] << outerA[next] << outerB[next] << outerB[i];
            QColor bandColor = tireFill;
            if ((i / 2) % 2 == 0) bandColor = bandColor.lighter(108);
            painter.setBrush(bandColor);
            painter.drawPolygon(band);

            if (!tireTexture.isNull()) {
                const double u0 = static_cast<double>(i) / segments;
                const double u1 = static_cast<double>(i + 1) / segments;
                drawTexturedTriangle(painter, tireTexture,
                    outerA[i], outerA[next], outerB[next],
                    QPointF(u0, 0.05), QPointF(u1, 0.05), QPointF(u1, 0.95));
                drawTexturedTriangle(painter, tireTexture,
                    outerA[i], outerB[next], outerB[i],
                    QPointF(u0, 0.05), QPointF(u1, 0.95), QPointF(u0, 0.95));
            }
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(tireFill);
        painter.drawPolygon(sideA);
        painter.drawPolygon(sideB);

        painter.setBrush(Qt::NoBrush);
        for (int i = 0; i < segments; ++i) {
            const int next = (i + 1) % segments;
            painter.drawLine(outerA[i], outerA[next]);
            painter.drawLine(outerB[i], outerB[next]);
            if (segments <= 20 || i % 2 == 0) {
                painter.setPen(QPen(QColor(105, 116, 132, 175), 0.75));
                painter.drawLine(outerA[i], outerB[i]);
                painter.setPen(tirePen);
            }
        }

        if (!externalRim) {
            QPen rimPen(QColor(177, 190, 207, 235), 1.15);
            painter.setPen(rimPen);
            for (int i = 0; i < segments; ++i) {
                const int next = (i + 1) % segments;
                painter.drawLine(rimA[i], rimA[next]);
                painter.drawLine(rimB[i], rimB[next]);
            }

            const ProjectedPoint centerA = project(nodeA->position);
            const ProjectedPoint centerB = project(nodeB->position);
            if (centerA.visible && centerB.visible) {
                const int spokeCount = std::clamp(wheel.rays / 2, 3, 12);
                painter.setPen(QPen(QColor(150, 166, 185, 205), 0.9));
                for (int i = 0; i < spokeCount; ++i) {
                    const int index = (i * segments) / spokeCount;
                    painter.drawLine(centerA.screen, rimA[index]);
                    painter.drawLine(centerB.screen, rimB[index]);
                }
                painter.setBrush(QColor(76, 91, 108));
                painter.setPen(QPen(QColor(195, 205, 218), 0.9));
                painter.drawEllipse(centerA.screen, 2.2, 2.2);
                painter.drawEllipse(centerB.screen, 2.2, 2.2);
            }
        }
    }
    painter.restore();
}

void Viewport3D::drawMarkers(QPainter &painter)
{
    // These are node-attached markers (including green ropables). If Nodes are
    // hidden, keep the whole node/marker layer hidden so markers do not look like
    // unselectable orphan points when the rest of the scene is toggled off.
    if (!document_ || !showNodes_) return;
    painter.save();
    for (const NodeMarker &marker : document_->markers) {
        if (hiddenMarkerSections_.contains(marker.section) || hiddenNodes_.contains(marker.nodeId)) continue;
        const Node *node = document_->findNode(marker.nodeId);
        if (!node) continue;
        const ProjectedPoint point = project(node->position);
        if (!point.visible) continue;
        QColor color = appearance_.markerColors.value(marker.section, QColor(255, 211, 89));
        color.setAlphaF(std::clamp(color.alphaF() * appearance_.nodeOpacity, 0.0, 1.0));
        const double half = 5.5 * appearance_.nodeSize;
        QPolygonF diamond;
        diamond << QPointF(point.screen.x(), point.screen.y() - half)
                << QPointF(point.screen.x() + half, point.screen.y())
                << QPointF(point.screen.x(), point.screen.y() + half)
                << QPointF(point.screen.x() - half, point.screen.y());
        painter.setPen(QPen(color.lighter(125), 1.0));
        painter.setBrush(color);
        painter.drawPolygon(diamond);
    }
    painter.restore();
}

void Viewport3D::drawAttachments(QPainter &painter)
{
    if (!document_ || !showAttachments_) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    for (const Attachment &attachment : document_->attachments) {
        const bool renderedMesh = std::any_of(document_->meshes.cbegin(), document_->meshes.cend(), [this, &attachment](const MeshInstance &instance) {
            if (instance.sourceLine != attachment.sourceLine) return false;
            const QString path = meshResolvedPaths_.value(instance.id);
            return !path.isEmpty() && meshGeometryCache_.value(path).loaded;
        });
        if (renderedMesh) continue;
        const Node *reference = document_->findNode(attachment.referenceNode);
        const Node *xNode = document_->findNode(attachment.xDirectionNode);
        const Node *yNode = document_->findNode(attachment.yDirectionNode);
        if (!reference || !xNode || !yNode) continue;

        const ProjectedPoint origin = project(reference->position);
        const ProjectedPoint xDirection = project(xNode->position);
        const ProjectedPoint yDirection = project(yNode->position);
        if (!origin.visible || !xDirection.visible || !yDirection.visible) continue;

        QColor color(197, 144, 255, 210);
        if (attachment.section.startsWith(QStringLiteral("flare"))) color = QColor(255, 193, 87, 225);
        if (attachment.section == QStringLiteral("airbrakes")) color = QColor(91, 218, 211, 220);
        QPen framePen(color, 1.0, Qt::DashLine);
        painter.setPen(framePen);
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(origin.screen, xDirection.screen);
        painter.drawLine(origin.screen, yDirection.screen);
        painter.drawLine(xDirection.screen, yDirection.screen);

        const Vec3 xVector = subtract(xNode->position, reference->position);
        const Vec3 yVector = subtract(yNode->position, reference->position);
        const Vec3 normal = normalized(cross(xVector, yVector));
        const Vec3 target = add(add(add(reference->position, scale(xVector, attachment.xOffset)),
                                    scale(yVector, attachment.yOffset)),
                                scale(normal, attachment.zOffset));
        const ProjectedPoint point = project(target);
        if (!point.visible) continue;

        painter.setPen(QPen(color.lighter(125), 1.0));
        painter.setBrush(color);
        painter.drawEllipse(point.screen, 4.2, 4.2);
        if (showMeshLabels_) {
            painter.setPen(color.lighter(135));
            painter.setFont(viewportFont(QStringLiteral("monospace"), 7));
            const QString label = attachment.section + (attachment.assetName.isEmpty() ? QString() : QStringLiteral(": ") + attachment.assetName);
            painter.drawText(point.screen + QPointF(5.0, -5.0), label.left(36));
        }
    }
    painter.restore();
}

void Viewport3D::paintGL()
{
    if (glFunctions_) {
        glFunctions_->glViewport(0, 0,
            static_cast<GLsizei>(width() * devicePixelRatioF()),
            static_cast<GLsizei>(height() * devicePixelRatioF()));
        glFunctions_->glClearColor(15.0f / 255.0f, 18.0f / 255.0f, 25.0f / 255.0f, 1.0f);
        glFunctions_->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    if (!document_ || document_->nodes.isEmpty()) {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        painter.setPen(QColor(151, 163, 181));
        painter.drawText(rect(), Qt::AlignCenter,
                         QStringLiteral("No valid nodes parsed yet\nCreate a document or edit the source code"));
        drawAxisGizmo(painter);
        return;
    }

    Vec3 minimum = document_->nodes.front().position;
    Vec3 maximum = minimum;
    for (const Node &node : document_->nodes) {
        minimum.x = std::min(minimum.x, node.position.x);
        minimum.y = std::min(minimum.y, node.position.y);
        minimum.z = std::min(minimum.z, node.position.z);
        maximum.x = std::max(maximum.x, node.position.x);
        maximum.y = std::max(maximum.y, node.position.y);
        maximum.z = std::max(maximum.z, node.position.z);
    }

    QVector<ProjectedPoint> projectedNodes;
    projectedNodes.reserve(document_->nodes.size());
    for (const Node &node : document_->nodes) projectedNodes.push_back(project(node.position));
    // The id-keyed table is only needed by the painter-based beam fallback;
    // building it every frame for the GPU path was wasted string hashing.
    QHash<QString, ProjectedPoint> projected;
    if (!gpuPipelineReady_ && showBeams_) {
        projected.reserve(document_->nodes.size());
        for (qsizetype i = 0; i < document_->nodes.size(); ++i)
            projected.insert(document_->nodes.at(i).id, projectedNodes.at(i));
    }

    // Draw CPU overlays that belong behind imported meshes first. All imported
    // mesh triangles are then rasterized by OpenGL without a face-count cap.
    {
        QPainter backgroundPainter(this);
        backgroundPainter.setRenderHint(QPainter::Antialiasing, true);
        backgroundPainter.setRenderHint(QPainter::TextAntialiasing, true);
        drawGrid(backgroundPainter, minimum, maximum);
        if (!gpuPipelineReady_) {
            drawCabTriangles(backgroundPainter);
            drawWheels(backgroundPainter);
            drawMeshInstancesFallback(backgroundPainter);
        }
    }

    if (gpuPipelineReady_) {
        drawGpuMeshInstances();
        drawGpuBeams();
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    // Keep a painter-based beam path only as a fallback for systems where the
    // OpenGL context or shader compiler is unavailable. It intentionally has no
    // link-count limit and clips beams by their endpoints only in fallback mode.
    if (!gpuPipelineReady_ && showBeams_) {
        for (const Link &link : document_->links) {
            if (!isLinkVisible(link)) continue;
            const auto aIt = projected.constFind(link.nodeA);
            const auto bIt = projected.constFind(link.nodeB);
            if (aIt == projected.cend() || bIt == projected.cend() || !aIt->visible || !bIt->visible) continue;
            if (isLinkSelected(link)) {
                painter.setPen(QPen(QColor(255, 235, 92, 245), 6.0, Qt::SolidLine, Qt::RoundCap));
                painter.drawLine(aIt->screen, bIt->screen);
            }
            const QColor color = link.isInvisible() ? QColor(130, 177, 218, 205) : linkColor(link.section);
            QPen pen(color, (link.section.startsWith(QStringLiteral("shock"))
                             || link.section == QStringLiteral("hydros")) ? 1.8 : 1.2,
                     Qt::SolidLine, Qt::RoundCap);
            painter.setPen(pen);
            painter.drawLine(aIt->screen, bIt->screen);
        }
    }

    drawMarkers(painter);
    drawAttachments(painter);
    drawWheelSkeletons(painter);
    drawGroupOverlays(painter, projectedNodes);
    if (gpuPipelineReady_) drawMeshLabels(painter);

    if (showNodes_) {
        const QSet<QString> selectedSet(selectedNodeIds_.cbegin(), selectedNodeIds_.cend());
        for (qsizetype nodeIndex = 0; nodeIndex < document_->nodes.size(); ++nodeIndex) {
            const Node &node = document_->nodes.at(nodeIndex);
            const ProjectedPoint p = projectedNodes.at(nodeIndex);
            if (!p.visible || hiddenNodes_.contains(node.id)) continue;
            const bool selected = selectedSet.contains(node.id);
            const double radius = (selected ? 5.7 : 2.6) * appearance_.nodeSize;
            QColor fill = appearance_.nodeColors.value(selected ? QStringLiteral("selected") : nodeKindOf(node.options),
                                                       selected ? QColor(255, 93, 83) : QColor(85, 230, 177));
            fill.setAlphaF(std::clamp(fill.alphaF() * appearance_.nodeOpacity, 0.0, 1.0));
            QColor outline = selected ? QColor(255, 245, 190) : QColor(8, 26, 28);
            outline.setAlphaF(appearance_.nodeOpacity);
            painter.setPen(QPen(outline, selected ? 1.6 : 0.7));
            painter.setBrush(fill);
            painter.drawEllipse(p.screen, radius, radius);
        }
    }

    drawNodeLabels(painter, projectedNodes);

    painter.setPen(QColor(142, 153, 172));
    painter.drawText(QRect(14, 12, width() - 28, 22), Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("%1  |  %2 nodes  |  %3 beams  |  %4 wheels  |  %5 cab triangles  |  %6")
                         .arg(document_->title)
                         .arg(document_->nodes.size())
                         .arg(document_->links.size())
                         .arg(document_->wheels.size())
                         .arg(document_->triangles.size())
                         .arg(orthographic_ ? QStringLiteral("orthographic") : QStringLiteral("perspective")));
    painter.drawText(QRect(14, height() - 28, width() - 28, 18), Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("Drag: orbit   Right/middle: pan   Double-click node: select its beams (Ctrl adds)   Shift+drag: box   1/3/7 views, 5 persp/ortho   R: fit"));
    drawToolOverlay(painter, projectedNodes);
    drawMoveGizmo(painter);
    drawAxisGizmo(painter);

    if (selectionBoxActive_ && dragging_) {
        const QRect selectionRect(selectionBoxStart_, selectionBoxCurrent_);
        painter.save();
        painter.setPen(QPen(QColor(110, 205, 255, 230), 1.2, Qt::DashLine));
        painter.setBrush(QColor(70, 160, 220, 42));
        painter.drawRect(selectionRect.normalized());
        painter.restore();
    }
}

Vec3 Viewport3D::selectionCenter() const
{
    if (!document_ || selectedNodeIds_.isEmpty()) return {};
    Vec3 center{};
    int count = 0;
    for (const QString &id : selectedNodeIds_) {
        const Node *node = document_->findNode(id);
        if (!node) continue;
        center.x += node->position.x;
        center.y += node->position.y;
        center.z += node->position.z;
        ++count;
    }
    if (count == 0) return {};
    center.x /= count;
    center.y /= count;
    center.z /= count;
    return center;
}

QPointF Viewport3D::moveAxisScreenVector(int axis) const
{
    if (!document_ || selectedNodeIds_.isEmpty() || axis < 0 || axis > 2) return {};

    const Vec3 centerWorld = selectionCenter();
    const ProjectedPoint center = project(centerWorld);
    if (!center.visible) return {};

    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const Vec3 toCamera{std::cos(pitch) * std::sin(yaw),
                        std::sin(pitch),
                        std::cos(pitch) * std::cos(yaw)};
    const Vec3 relative = subtract(centerWorld, target_);
    const double cameraDepth = distance_ - dot(relative, toCamera);
    if (!orthographic_ && cameraDepth <= nearPlane()) return {};

    // Choose a world-space axis length that would project to about 72 px when
    // viewed side-on. Projecting its real endpoint preserves foreshortening and
    // perspective, instead of forcing every axis to the same screen length.
    const double worldLength = 72.0 / pixelsPerUnitAt(cameraDepth);
    Vec3 axisVector{};
    if (axis == 0) axisVector.x = worldLength;
    else if (axis == 1) axisVector.y = worldLength;
    else axisVector.z = worldLength;

    const ProjectedPoint endpoint = project(add(centerWorld, axisVector));
    if (!endpoint.visible) return {};
    return endpoint.screen - center.screen;
}

QPointF Viewport3D::moveAxisScreenDirection(int axis) const
{
    QPointF direction = moveAxisScreenVector(axis);
    const double length = std::hypot(direction.x(), direction.y());
    if (length < 0.5) return {};
    return direction / length;
}

int Viewport3D::hitTestMoveGizmo(const QPointF &position) const
{
    if (!showNodes_ || !document_ || selectedNodeIds_.isEmpty()) return -1;
    const ProjectedPoint center = project(selectionCenter());
    if (!center.visible) return -1;

    for (int axis = 0; axis < 3; ++axis) {
        const QPointF segment = moveAxisScreenVector(axis);
        const double lengthSquared = segment.x() * segment.x() + segment.y() * segment.y();
        if (lengthSquared < 64.0) continue;
        const QPointF fromStart = position - center.screen;
        const double t = (fromStart.x() * segment.x() + fromStart.y() * segment.y()) / lengthSquared;
        if (t < 0.16 || t > 1.10) continue;
        const QPointF closest = center.screen + segment * t;
        const double distance = std::hypot(position.x() - closest.x(), position.y() - closest.y());
        if (distance <= 10.0) return axis;
    }
    return -1;
}

void Viewport3D::drawMoveGizmo(QPainter &painter) const
{
    if (!showNodes_ || !document_ || selectedNodeIds_.isEmpty()) return;
    const ProjectedPoint center = project(selectionCenter());
    if (!center.visible) return;

    struct AxisItem { QColor color; QString label; };
    const AxisItem axes[] = {
        {QColor(255, 86, 86), QStringLiteral("X")},
        {QColor(80, 225, 137), QStringLiteral("Y")},
        {QColor(83, 159, 255), QStringLiteral("Z")}
    };

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (int axis = 0; axis < 3; ++axis) {
        const QPointF segment = moveAxisScreenVector(axis);
        const double length = std::hypot(segment.x(), segment.y());
        if (length < 8.0) continue;
        const QPointF direction = segment / length;
        const QPointF end = center.screen + segment;
        const QPointF perpendicular(-direction.y(), direction.x());
        painter.setPen(QPen(QColor(0, 0, 0, 150), 6.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(center.screen, end);
        painter.setPen(QPen(axes[axis].color, 3.4, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(center.screen, end);

        const double arrowLength = std::min(12.0, std::max(6.0, length * 0.22));
        QPolygonF arrow;
        arrow << end
              << end - direction * arrowLength + perpendicular * 5.0
              << end - direction * arrowLength - perpendicular * 5.0;
        painter.setPen(Qt::NoPen);
        painter.setBrush(axes[axis].color);
        painter.drawPolygon(arrow);
        painter.setPen(axes[axis].color.lighter(120));
        painter.setFont(viewportFont(QStringLiteral("sans-serif"), 9, QFont::DemiBold));
        painter.drawText(end + direction * 5.0 + QPointF(3.0, -4.0), axes[axis].label);
    }
    painter.setPen(QPen(QColor(235, 242, 252), 1.0));
    painter.setBrush(QColor(28, 35, 46));
    painter.drawEllipse(center.screen, 4.5, 4.5);
    painter.restore();
}

void Viewport3D::beginMoveGizmoDrag(int axis, const QPoint &position)
{
    dragAxis_ = axis;
    dragOriginalPositions_.clear();
    lastTransformBeforePositions_.clear();
    if (!document_ || axis < 0 || axis > 2) return;

    for (const QString &id : selectedNodeIds_) {
        if (const Node *node = document_->findNode(id)) {
            dragOriginalPositions_.insert(id, node->position);
        }
    }
    if (dragOriginalPositions_.isEmpty()) {
        dragAxis_ = -1;
        return;
    }

    dragAxisDirection_ = moveAxisScreenDirection(axis);
    const Vec3 centerWorld = selectionCenter();
    const ProjectedPoint centerScreen = project(centerWorld);
    Vec3 unitAxis{};
    if (axis == 0) unitAxis.x = 1.0;
    else if (axis == 1) unitAxis.y = 1.0;
    else unitAxis.z = 1.0;
    const ProjectedPoint endpoint = project(add(centerWorld, unitAxis));
    if (centerScreen.visible && endpoint.visible) {
        const double pixels = std::hypot(endpoint.screen.x() - centerScreen.screen.x(),
                                          endpoint.screen.y() - centerScreen.screen.y());
        dragPixelsPerWorldUnit_ = pixels > 0.5 ? pixels : 1.0;
    } else {
        dragPixelsPerWorldUnit_ = 1.0;
    }
    if (std::hypot(dragAxisDirection_.x(), dragAxisDirection_.y()) < 0.5) {
        dragAxis_ = -1;
        dragOriginalPositions_.clear();
        return;
    }
    Q_UNUSED(position);
}

void Viewport3D::updateMoveGizmoDrag(const QPoint &position)
{
    if (!document_ || dragAxis_ < 0 || dragOriginalPositions_.isEmpty()) return;
    const QPoint delta = position - pressPosition_;
    const double screenDelta = delta.x() * dragAxisDirection_.x() + delta.y() * dragAxisDirection_.y();
    double worldDelta = screenDelta / std::max(dragPixelsPerWorldUnit_, 1.0e-6);
    worldDelta = std::round(worldDelta / moveStep_) * moveStep_;

    meshWorldPositionCache_.clear();
    gpuMeshBuffersDirty_ = true;
    for (auto it = dragOriginalPositions_.cbegin(); it != dragOriginalPositions_.cend(); ++it) {
        Vec3 positionValue = it.value();
        if (dragAxis_ == 0) positionValue.x += worldDelta;
        else if (dragAxis_ == 1) positionValue.y += worldDelta;
        else positionValue.z += worldDelta;
        document_->setNodePosition(it.key(), positionValue);
    }
    update();
}

void Viewport3D::drawAxisGizmo(QPainter &painter) const
{
    const double yaw = qDegreesToRadians(yaw_);
    const double pitch = qDegreesToRadians(pitch_);
    const Vec3 right{std::cos(yaw), 0.0, -std::sin(yaw)};
    const Vec3 up{-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)};

    const QPointF origin(width() - 62.0, height() - 62.0);
    constexpr double axisLength = 36.0;
    const auto screenVector = [&](const Vec3 &axis) {
        // Keep the projected components: normalizing these vectors makes all
        // axes the same length and incorrectly hides their foreshortening.
        return QPointF(dot(axis, right), -dot(axis, up)) * axisLength;
    };

    struct AxisItem { Vec3 direction; QColor color; QString label; };
    const AxisItem axes[] = {
        {{1.0, 0.0, 0.0}, QColor(255, 91, 91), QStringLiteral("X")},
        {{0.0, 1.0, 0.0}, QColor(92, 224, 145), QStringLiteral("Y")},
        {{0.0, 0.0, 1.0}, QColor(92, 165, 255), QStringLiteral("Z")}
    };

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (const AxisItem &axis : axes) {
        const QPointF vector = screenVector(axis.direction);
        const double length = std::hypot(vector.x(), vector.y());
        if (length < 2.5) continue;
        const QPointF unit = vector / length;
        const QPointF end = origin + vector;
        const QPointF perpendicular(-unit.y(), unit.x());
        painter.setPen(QPen(axis.color, 2.2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(origin, end);

        const double arrowLength = std::min(7.0, length * 0.35);
        QPolygonF arrow;
        arrow << end
              << end - unit * arrowLength + perpendicular * 3.0
              << end - unit * arrowLength - perpendicular * 3.0;
        painter.setPen(Qt::NoPen);
        painter.setBrush(axis.color);
        painter.drawPolygon(arrow);
        painter.setPen(axis.color.lighter(115));
        painter.setFont(viewportFont(QStringLiteral("sans-serif"), 8, QFont::DemiBold));
        painter.drawText(end + unit * 3.0 + QPointF(-3.0, 4.0), axis.label);
    }
    painter.restore();
}

void Viewport3D::mousePressEvent(QMouseEvent *event)
{
    pressedButton_ = event->button();
    pressModifiers_ = event->modifiers();
    pressPosition_ = event->position().toPoint();
    lastMousePosition_ = pressPosition_;
    dragging_ = false;
    dragAxis_ = -1;
    selectionBoxActive_ = false;
    selectionBoxAdditive_ = false;
    selectionBoxOriginalSelection_.clear();
    dragOriginalPositions_.clear();
    setFocus(Qt::MouseFocusReason);
    emit activated();

    if (pressedButton_ == Qt::LeftButton && tool_ == Tool::Select) {
        const int axis = hitTestMoveGizmo(event->position());
        if (axis >= 0) {
            beginMoveGizmoDrag(axis, pressPosition_);
        } else if (event->modifiers().testFlag(Qt::ShiftModifier)) {
            selectionBoxActive_ = true;
            selectionBoxStart_ = pressPosition_;
            selectionBoxCurrent_ = pressPosition_;
            selectionBoxAdditive_ = event->modifiers().testFlag(Qt::ControlModifier);
            selectionBoxOriginalSelection_ = selectedNodeIds_;
        }
    }
    event->accept();
}

void Viewport3D::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint current = event->position().toPoint();
    const QPoint delta = current - lastMousePosition_;
    if (pressedButton_ != Qt::NoButton && (current - pressPosition_).manhattanLength() > 3) {
        dragging_ = true;
    }
    hoverPosition_ = event->position();
    hoverActive_ = true;
    if (tool_ != Tool::Select) update();

    if (selectionBoxActive_ && pressedButton_ == Qt::LeftButton) {
        selectionBoxCurrent_ = current;
        update();
    } else if (dragging_ && pressedButton_ == Qt::LeftButton && dragAxis_ >= 0) {
        updateMoveGizmoDrag(current);
    } else if (dragging_ && pressedButton_ == Qt::LeftButton) {
        // Preserve the requested vertical orbit direction for the camera.
        yaw_ -= delta.x() * 0.55;
        pitch_ = std::clamp(pitch_ + delta.y() * 0.45, -85.0, 85.0);
        update();
    } else if (dragging_ && (pressedButton_ == Qt::RightButton || pressedButton_ == Qt::MiddleButton)) {
        const double scaleFactor = distance_ / std::max(1, height()) * 1.7;
        const double yaw = qDegreesToRadians(yaw_);
        const double pitch = qDegreesToRadians(pitch_);
        const Vec3 right{std::cos(yaw), 0.0, -std::sin(yaw)};
        const Vec3 up{-std::sin(pitch) * std::sin(yaw), std::cos(pitch), -std::sin(pitch) * std::cos(yaw)};
        target_.x -= right.x * delta.x() * scaleFactor;
        target_.y -= right.y * delta.x() * scaleFactor;
        target_.z -= right.z * delta.x() * scaleFactor;
        target_.x += up.x * delta.y() * scaleFactor;
        target_.y += up.y * delta.y() * scaleFactor;
        target_.z += up.z * delta.y() * scaleFactor;
        update();
    }

    lastMousePosition_ = current;
    updateCursor();
    event->accept();
}

void Viewport3D::mouseReleaseEvent(QMouseEvent *event)
{
    bool wasClick = !dragging_ && (event->position().toPoint() - pressPosition_).manhattanLength() <= 5;
    const Qt::MouseButton button = pressedButton_;
    const int activeDragAxis = dragAxis_;
    const QPoint releasePosition = event->position().toPoint();
    pressedButton_ = Qt::NoButton;

    if (button == Qt::LeftButton && selectionBoxActive_) {
        const bool didDragBox = (releasePosition - selectionBoxStart_).manhattanLength() > 5;
        const QRect selectionRect(selectionBoxStart_, releasePosition);
        const bool additive = selectionBoxAdditive_;
        const QStringList originalSelection = selectionBoxOriginalSelection_;
        selectionBoxActive_ = false;
        selectionBoxOriginalSelection_.clear();
        dragging_ = false;

        if (didDragBox && document_) {
            QStringList nextSelection = additive ? originalSelection : QStringList{};
            const QRect normalizedRect = selectionRect.normalized();
            if (showNodes_) {
                for (const Node &node : document_->nodes) {
                    const ProjectedPoint point = project(node.position);
                    if (!point.visible || !normalizedRect.contains(point.screen.toPoint())) continue;
                    if (!nextSelection.contains(node.id)) nextSelection.push_back(node.id);
                }
            }

            selectedNodeIds_ = nextSelection;
            if (!additive) {
                selectedLinkKeys_.clear();
                selectedTriangleKeys_.clear();
            }
            activeNode_ = selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last();
            selectedBeamNodeA_.clear();
            selectedBeamNodeB_.clear();
            selectedBeamSection_.clear();
            selectedBeamSourceLine_ = -1;
            selectedBeamIdentityFound_ = false;
            if (selectedNodeIds_.isEmpty()) {
                emit selectionCleared();
            } else {
                emit nodeSelectionChanged(selectedNodeIds_, activeNode_);
                emit nodeSelected(activeNode_);
            }
            emit selectionSetChanged();
            update();
            updateCursor();
            event->accept();
            return;
        }

        // Shift-click without dragging behaves like a regular modifier click.
        wasClick = (releasePosition - pressPosition_).manhattanLength() <= 5;
    }

    dragging_ = false;
    pressedButton_ = Qt::NoButton;

    if (button == Qt::LeftButton && activeDragAxis >= 0) {
        if (dragAxis_ >= 0 && !dragOriginalPositions_.isEmpty()) {
            bool changed = false;
            for (auto it = dragOriginalPositions_.cbegin(); it != dragOriginalPositions_.cend(); ++it) {
                const Node *node = document_ ? document_->findNode(it.key()) : nullptr;
                if (node && (node->position.x != it.value().x || node->position.y != it.value().y
                             || node->position.z != it.value().z)) {
                    changed = true;
                    break;
                }
            }
            if (changed) {
                lastTransformBeforePositions_ = dragOriginalPositions_;
                emit nodeTransformCommitted();
            }
        }
        dragAxis_ = -1;
        dragOriginalPositions_.clear();
        updateCursor();
        update();
        event->accept();
        return;
    }

    if (wasClick && document_ && tool_ != Tool::Select) {
        if (button == Qt::LeftButton) {
            if (tool_ == Tool::PlaceNode) {
                Vec3 point;
                if (placementPoint(event->position(), &point)) emit nodePlaceRequested(point.x, point.y, point.z);
            } else {
                const int index = nodeIndexAt(event->position(), 14.0);
                if (index >= 0) {
                    // A copy: the slot may replace the document the reference points into.
                    const QString pickedId = document_->nodes.at(index).id;
                    emit nodePickRequested(pickedId);
                }
            }
        } else if (button == Qt::RightButton) {
            emit toolCancelRequested();
        }
        updateCursor();
        event->accept();
        return;
    }

    if (wasClick && button == Qt::LeftButton && document_) {
        const QPointF clickPosition = event->position();
        double bestNodeDistance = 13.0;
        QString bestNodeId;
        if (showNodes_) {
            for (const Node &node : document_->nodes) {
                const ProjectedPoint point = project(node.position);
                if (!point.visible) continue;
                const double distance = std::hypot(point.screen.x() - clickPosition.x(),
                                                   point.screen.y() - clickPosition.y());
                if (distance < bestNodeDistance) {
                    bestNodeDistance = distance;
                    bestNodeId = node.id;
                }
            }
        }

        if (!bestNodeId.isEmpty()) {
            const bool extendSelection = pressModifiers_.testFlag(Qt::ControlModifier)
                                      || pressModifiers_.testFlag(Qt::ShiftModifier);
            if (!extendSelection) {
                selectedNodeIds_ = QStringList{bestNodeId};
                selectedLinkKeys_.clear();
                selectedTriangleKeys_.clear();
            } else if (selectedNodeIds_.contains(bestNodeId)) {
                selectedNodeIds_.removeAll(bestNodeId);
            } else {
                selectedNodeIds_.push_back(bestNodeId);
            }

            if (selectedNodeIds_.contains(bestNodeId)) activeNode_ = bestNodeId;
            else activeNode_ = selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last();
            selectedBeamNodeA_.clear();
            selectedBeamNodeB_.clear();
            selectedBeamSection_.clear();
            selectedBeamSourceLine_ = -1;
            selectedBeamIdentityFound_ = false;

            if (selectedNodeIds_.isEmpty()) {
                emit selectionCleared();
            } else {
                emit nodeSelectionChanged(selectedNodeIds_, activeNode_);
                emit nodeSelected(activeNode_);
            }
            emit selectionSetChanged();
            update();
        } else {
            auto pointToSegmentDistance = [](const QPointF &point, const QPointF &a, const QPointF &b) {
                const double vx = b.x() - a.x();
                const double vy = b.y() - a.y();
                const double lengthSquared = vx * vx + vy * vy;
                if (lengthSquared <= 1.0e-9) {
                    return std::hypot(point.x() - a.x(), point.y() - a.y());
                }
                const double wx = point.x() - a.x();
                const double wy = point.y() - a.y();
                const double t = std::clamp((wx * vx + wy * vy) / lengthSquared, 0.0, 1.0);
                const double closestX = a.x() + t * vx;
                const double closestY = a.y() + t * vy;
                return std::hypot(point.x() - closestX, point.y() - closestY);
            };

            double bestBeamDistance = 7.5;
            int bestSourceLine = -1;
            QString bestSection;
            QString bestNodeA;
            QString bestNodeB;
            if (showBeams_) {
                for (const Link &beam : document_->links) {
                    if (!isLinkVisible(beam)) continue;
                    const Node *nodeA = document_->findNode(beam.nodeA);
                    const Node *nodeB = document_->findNode(beam.nodeB);
                    if (!nodeA || !nodeB) continue;
                    const ProjectedPoint a = project(nodeA->position);
                    const ProjectedPoint b = project(nodeB->position);
                    if (!a.visible || !b.visible) continue;
                    const double distance = pointToSegmentDistance(clickPosition, a.screen, b.screen);
                    if (distance < bestBeamDistance) {
                        bestBeamDistance = distance;
                        bestSourceLine = beam.sourceLine;
                        bestSection = beam.section;
                        bestNodeA = beam.nodeA;
                        bestNodeB = beam.nodeB;
                    }
                }
            }
            if (bestSourceLine >= 0) {
                const bool extend = pressModifiers_.testFlag(Qt::ControlModifier)
                                 || pressModifiers_.testFlag(Qt::ShiftModifier);
                const QString key = linkKey(bestNodeA, bestNodeB);
                if (extend) {
                    if (selectedLinkKeys_.contains(key)) selectedLinkKeys_.remove(key);
                    else selectedLinkKeys_.insert(key);
                    update();
                } else {
                    setSelectedBeam(bestSourceLine, bestSection, bestNodeA, bestNodeB);
                    selectedLinkKeys_.insert(key);
                    emit beamSelected(bestSourceLine, bestSection, bestNodeA, bestNodeB);
                }
                emit selectionSetChanged();
            } else {
                clearSelection();
                emit selectionCleared();
                emit selectionSetChanged();
            }
        }
    }
    updateCursor();
    event->accept();
}

void Viewport3D::wheelEvent(QWheelEvent *event)
{
    const double steps = event->angleDelta().y() / 120.0;
    distance_ = std::clamp(distance_ * std::pow(0.86, steps), 0.5, 1.0e7);
    update();
    event->accept();
}

void Viewport3D::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && tool_ != Tool::Select) {
        emit toolCancelRequested();
        event->accept();
        return;
    }
    if (!keyBindings_.isEmpty() && event->key() != Qt::Key_unknown) {
        Qt::KeyboardModifiers modifiers = event->modifiers();
        modifiers.setFlag(Qt::KeypadModifier, false);
        const QKeySequence sequence(QKeyCombination(modifiers, static_cast<Qt::Key>(event->key())));
        const auto binding = keyBindings_.constFind(sequence.toString(QKeySequence::PortableText));
        if (binding != keyBindings_.cend()) {
            emit commandRequested(binding.value());
            event->accept();
            return;
        }
    }
    if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_A) {
        if (document_) {
            QStringList allNodeIds;
            allNodeIds.reserve(document_->nodes.size());
            for (const Node &node : document_->nodes) allNodeIds.push_back(node.id);
            selectedNodeIds_ = allNodeIds;
            activeNode_ = selectedNodeIds_.isEmpty() ? QString() : selectedNodeIds_.last();
            selectedBeamNodeA_.clear();
            selectedBeamNodeB_.clear();
            selectedBeamSection_.clear();
            selectedBeamSourceLine_ = -1;
            selectedBeamIdentityFound_ = false;
            if (selectedNodeIds_.isEmpty()) {
                emit selectionCleared();
            } else {
                emit nodeSelectionChanged(selectedNodeIds_, activeNode_);
                emit nodeSelected(activeNode_);
            }
            update();
        }
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Delete) {
        if (!selectedNodeIds_.isEmpty()) {
            emit deleteSelectedNodesRequested(selectedNodeIds_);
            event->accept();
            return;
        }
    }
    if (event->key() == Qt::Key_R) {
        fitCamera();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_L) {
        emit toggleLabelsRequested();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void Viewport3D::mouseDoubleClickEvent(QMouseEvent *event)
{
    pressedButton_ = Qt::NoButton;
    dragging_ = false;
    if (event->button() != Qt::LeftButton || !document_ || tool_ != Tool::Select) {
        event->accept();
        return;
    }
    const int index = nodeIndexAt(event->position(), 14.0);
    if (index >= 0) selectAttached(document_->nodes.at(index).id, event->modifiers().testFlag(Qt::ControlModifier));
    event->accept();
}

void Viewport3D::leaveEvent(QEvent *event)
{
    hoverActive_ = false;
    if (tool_ != Tool::Select) update();
    QOpenGLWidget::leaveEvent(event);
}

void Viewport3D::updateCursor()
{
    if (pressedButton_ == Qt::RightButton || pressedButton_ == Qt::MiddleButton) {
        setCursor(Qt::ClosedHandCursor);
    } else if (pressedButton_ == Qt::LeftButton && dragging_) {
        setCursor(Qt::SizeAllCursor);
    } else if (tool_ != Tool::Select) {
        setCursor(Qt::CrossCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

QStringList Viewport3D::beamTypeNames()
{
    return {QStringLiteral("beams"), QStringLiteral("shocks"), QStringLiteral("shocks2"), QStringLiteral("shocks3"),
            QStringLiteral("hydros"), QStringLiteral("commands"), QStringLiteral("commands2"), QStringLiteral("ropes"),
            QStringLiteral("ties"), QStringLiteral("animators"), QStringLiteral("rotators"), QStringLiteral("triggers"),
            QStringLiteral("exhausts"), QStringLiteral("slidenodes"), QStringLiteral("railgroups"),
            QStringLiteral("invisible"), QStringLiteral("selected")};
}

QStringList Viewport3D::nodeKindNames()
{
    return {QStringLiteral("node"), QStringLiteral("selected"), QStringLiteral("loaded"), QStringLiteral("hook"),
            QStringLiteral("exhaust"), QStringLiteral("nocontact"), QStringLiteral("buoyancy"), QStringLiteral("terrain")};
}

QStringList Viewport3D::markerTypeNames()
{
    return {QStringLiteral("slidenodes"), QStringLiteral("exhausts"), QStringLiteral("fixes"), QStringLiteral("contacters"),
            QStringLiteral("hooks"), QStringLiteral("ties"), QStringLiteral("ropables")};
}

Viewport3D::Appearance Viewport3D::defaultAppearance()
{
    Appearance appearance;
    for (const QString &type : beamTypeNames()) {
        if (type == QLatin1String("invisible")) appearance.beamColors.insert(type, QColor(130, 177, 218, 205));
        else if (type == QLatin1String("selected")) appearance.beamColors.insert(type, QColor(255, 235, 92, 245));
        else appearance.beamColors.insert(type, linkColor(type));
    }
    appearance.nodeColors = {
        {QStringLiteral("node"), QColor(85, 230, 177)}, {QStringLiteral("selected"), QColor(255, 93, 83)},
        {QStringLiteral("loaded"), QColor(120, 190, 255)}, {QStringLiteral("hook"), QColor(255, 150, 95)},
        {QStringLiteral("exhaust"), QColor(255, 130, 75)}, {QStringLiteral("nocontact"), QColor(170, 175, 190)},
        {QStringLiteral("buoyancy"), QColor(90, 160, 255)}, {QStringLiteral("terrain"), QColor(200, 160, 255)}
    };
    appearance.markerColors = {
        {QStringLiteral("slidenodes"), QColor(180, 215, 100)}, {QStringLiteral("exhausts"), QColor(255, 211, 89)},
        {QStringLiteral("fixes"), QColor(255, 108, 92)}, {QStringLiteral("contacters"), QColor(255, 211, 89)},
        {QStringLiteral("hooks"), QColor(255, 150, 95)}, {QStringLiteral("ties"), QColor(255, 211, 89)},
        {QStringLiteral("ropables"), QColor(100, 235, 170)}
    };
    return appearance;
}

void Viewport3D::setAppearance(const Appearance &appearance)
{
    appearance_ = appearance;
    update();
}

QString Viewport3D::nodeKindOf(const QString &options)
{
    if (options.contains(QLatin1Char('l'))) return QStringLiteral("loaded");
    if (options.contains(QLatin1Char('h'))) return QStringLiteral("hook");
    if (options.contains(QLatin1Char('x')) || options.contains(QLatin1Char('y'))) return QStringLiteral("exhaust");
    if (options.contains(QLatin1Char('c'))) return QStringLiteral("nocontact");
    if (options.contains(QLatin1Char('b'))) return QStringLiteral("buoyancy");
    if (options.contains(QLatin1Char('e'))) return QStringLiteral("terrain");
    return QStringLiteral("node");
}

} // namespace nbeditor
