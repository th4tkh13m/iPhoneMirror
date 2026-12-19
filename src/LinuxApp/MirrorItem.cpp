// SPDX-License-Identifier: GPL-3.0-only

#include "VulkanFrame.h"

#include "MirrorItem.h"

#include <QDebug>
#include <QFile>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGRendererInterface>
#include <QSGTextureMaterial>
#include <QtQuick/qsgtexture_platform.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace {

constexpr int PollIntervalMs = 4;
// A size has to hold still this long before the renderer is rebuilt for it, so
// dragging a window edge does not rebuild it on every step.
constexpr int ResizeSettleMs = 200;
constexpr int MaximumRenderDimension = 4096;
constexpr int CornerSegments = 12;
const QSize PlaceholderSize(590, 1278);

[[nodiscard]] QRectF fit(const QSizeF& content, const QSizeF& bounds) {
    if (content.isEmpty() || bounds.isEmpty()) return {};
    const auto scaled = content.scaled(bounds, Qt::KeepAspectRatio);
    return {(bounds.width() - scaled.width()) / 2,
        (bounds.height() - scaled.height()) / 2, scaled.width(), scaled.height()};
}

// A rounded rectangle as a triangle strip: the outline's left and right sides
// are walked together from top to bottom.
void shape(QSGGeometry& geometry, const QRectF& rect, qreal radius) {
    radius = std::clamp(radius, 0.0, std::min(rect.width(), rect.height()) / 2);
    const int rows = radius > 0 ? 2 * (CornerSegments + 1) : 2;
    geometry.allocate(rows * 2);
    auto* vertex = geometry.vertexDataAsTexturedPoint2D();
    const auto put = [&](qreal x, qreal y) {
        (vertex++)->set(static_cast<float>(x), static_cast<float>(y),
            static_cast<float>((x - rect.left()) / rect.width()),
            static_cast<float>((y - rect.top()) / rect.height()));
    };
    if (radius <= 0) {
        for (const auto y : {rect.top(), rect.bottom()}) {
            put(rect.left(), y);
            put(rect.right(), y);
        }
        return;
    }
    for (const bool bottom : {false, true}) {
        for (int step = 0; step <= CornerSegments; ++step) {
            const int index = bottom ? CornerSegments - step : step;
            const double angle = M_PI_2 * index / CornerSegments;
            const qreal inset = radius * (1 - std::sin(angle));
            const qreal depth = radius * (1 - std::cos(angle));
            const qreal y = bottom ? rect.bottom() - depth : rect.top() + depth;
            put(rect.left() + inset, y);
            put(rect.right() - inset, y);
        }
    }
}

class PictureNode final : public QSGGeometryNode {
public:
    PictureNode() : geometry_(QSGGeometry::defaultAttributes_TexturedPoint2D(), 0) {
        geometry_.setDrawingMode(QSGGeometry::DrawTriangleStrip);
        setGeometry(&geometry_);
        setMaterial(&material_);
    }
    QSGGeometry geometry_;
    QSGOpaqueTextureMaterial material_;
};

} // namespace

MirrorItem::MirrorItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &MirrorItem::poll);
    timer_.start(PollIntervalMs);
}

MirrorItem::~MirrorItem() = default;

void MirrorItem::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    emit activeChanged();
    if (!active) {
        latest_id_ = 0;
        if (has_picture_) {
            has_picture_ = false;
            emit hasPictureChanged();
        }
    }
    update();
}

void MirrorItem::setCornerRadius(qreal radius) {
    if (qFuzzyCompare(corner_radius_, radius)) return;
    corner_radius_ = radius;
    emit cornerRadiusChanged();
    update();
}

bool MirrorItem::setTestImage(const QString& path, const QSize& size) {
    QFile file(path);
    const qint64 bytes = qint64(size.width()) * size.height() * 3 / 2;
    if (size.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() < bytes)
        return false;
    test_image_ = file.read(bytes);
    source_size_ = size;
    emit sourceSizeChanged();
    // A new identity, so the next frame is rendered.
    ++latest_id_;
    return test_image_.size() == bytes;
}

QRectF MirrorItem::pictureRect() const {
    return has_picture_ ? fit(source_size_, size()) : QRectF();
}

// Core letterboxes into whatever target it has, so the target takes the frame's
// shape at the size it will occupy on screen.
QSize MirrorItem::desiredRenderSize() const {
    if (source_size_.isEmpty() || !window()) return PlaceholderSize;
    const auto scale = window()->effectiveDevicePixelRatio();
    auto fitted = fit(source_size_, size() * scale).size().toSize();
    fitted = fitted.boundedTo({MaximumRenderDimension, MaximumRenderDimension});
    return {std::max(2, fitted.width() & ~1), std::max(2, fitted.height() & ~1)};
}

void MirrorItem::poll() {
    bool changed = false;
    if (active_) {
        std::uint32_t width{};
        std::uint32_t height{};
        std::int64_t id{};
        if (im_linux_preview_latest_frame(&width, &height, &id) == 0) {
            const QSize source(static_cast<int>(width), static_cast<int>(height));
            if (source != source_size_) {
                source_size_ = source;
                emit sourceSizeChanged();
                changed = true;
            }
            changed = changed || id != latest_id_;
            latest_id_ = id;
        }
    }
    const auto wanted = desiredRenderSize();
    if (wanted != wanted_size_) {
        wanted_size_ = wanted;
        wanted_since_.restart();
        resize_due_ = true;
    } else if (resize_due_ && wanted_since_.elapsed() >= ResizeSettleMs) {
        resize_due_ = false;
        changed = true;
    }
    if (changed || !announced_ready_) update();
}

void MirrorItem::report(const QString& message) {
    qWarning().noquote() << "preview:" << message;
    // Queued: this runs on the render thread.
    QMetaObject::invokeMethod(this, [this, message] {
        error_ = message;
        emit errorChanged();
    }, Qt::QueuedConnection);
}

void MirrorItem::closePreview() {
    texture_.reset();
    frame_.reset();
    im_linux_preview_close();
    render_size_ = {};
    filled_ = false;
}

#if QT_VERSION < QT_VERSION_CHECK(6, 6, 0)
namespace {
[[nodiscard]] std::optional<std::uint32_t> first_graphics_family(
    VkPhysicalDevice physical) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
    for (std::uint32_t index = 0; index < count; ++index)
        if (families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) return index;
    return std::nullopt;
}
} // namespace
#endif

bool MirrorItem::openPreview(const QSize& size) {
    auto* interface = window()->rendererInterface();
    if (interface->graphicsApi() != QSGRendererInterface::Vulkan) {
        report("The window is not using Vulkan.");
        return false;
    }
    const auto resource = [&](QSGRendererInterface::Resource which) {
        return interface->getResource(window(), which);
    };
    const auto* physical = static_cast<VkPhysicalDevice*>(
        resource(QSGRendererInterface::PhysicalDeviceResource));
    const auto* device = static_cast<VkDevice*>(
        resource(QSGRendererInterface::DeviceResource));
    const auto* queue = static_cast<VkQueue*>(
        resource(QSGRendererInterface::CommandQueueResource));
    if (!physical || !device || !queue) {
        report("Qt did not expose its Vulkan device.");
        return false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const auto* family = static_cast<std::uint32_t*>(
        resource(QSGRendererInterface::GraphicsQueueFamilyIndexResource));
    if (!family) {
        report("Qt did not expose its Vulkan queue family.");
        return false;
    }
#else
    // Qt before 6.6 does not name the family of its queue. Its Vulkan backend
    // takes the first family that can draw and present, which on every driver
    // seen is the first graphics family.
    const auto graphics_family = first_graphics_family(*physical);
    if (!graphics_family) {
        report("The GPU has no graphics queue.");
        return false;
    }
    const auto* family = &*graphics_family;
#endif

    VkPhysicalDeviceIDProperties identity{};
    identity.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &identity;
    vkGetPhysicalDeviceProperties2(*physical, &properties);

    // The old importer goes first: it holds the old surface.
    texture_.reset();
    frame_.reset();
    filled_ = false;
    if (const auto status = im_linux_preview_open(
            static_cast<std::uint32_t>(size.width()),
            static_cast<std::uint32_t>(size.height()), identity.deviceUUID);
        status != 0) {
        report(QString("Core could not open a renderer (%1).").arg(status));
        return false;
    }
    iPhoneMirror::LinuxPreviewSurface surface{};
    if (im_linux_preview_describe(&surface) != 0 || surface.valid == 0) {
        report("Core cannot share its image on this GPU.");
        return false;
    }
    auto frame = std::make_unique<VulkanFrame>(*physical, *device, *queue, *family);
    std::string error;
    if (!frame->import(surface, error)) {
        report(QString::fromStdString(error));
        return false;
    }
    frame_ = std::move(frame);
    texture_.reset(QNativeInterface::QSGVulkanTexture::fromNative(frame_->image(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, window(), size));
    if (!texture_) {
        report("Qt could not wrap the preview image.");
        return false;
    }
    texture_->setFiltering(QSGTexture::Linear);
    render_size_ = size;
    return true;
}

QSGNode* MirrorItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    auto* node = static_cast<PictureNode*>(old);
    const auto drop = [&]() -> QSGNode* {
        delete node;
        return nullptr;
    };
    if (broken_ || !window()) return drop();

    const bool first = render_size_.isEmpty();
    const bool shape_changed = !first && !source_size_.isEmpty() &&
        std::abs(static_cast<double>(render_size_.width()) / render_size_.height() -
            static_cast<double>(source_size_.width()) / source_size_.height()) > 0.01;
    // A rotation rebuilds at once; a plain resize waits for the size to settle
    // and lets Qt scale the old picture meanwhile.
    if (first || shape_changed ||
        (!resize_due_ && wanted_size_.isValid() && wanted_size_ != render_size_)) {
        const auto size = desiredRenderSize();
        delete node;
        node = nullptr;
        if (!openPreview(size)) {
            broken_ = true;
            return nullptr;
        }
        presented_id_ = 0;
    }
    if (!announced_ready_) {
        announced_ready_ = true;
        QMetaObject::invokeMethod(this, &MirrorItem::graphicsReady,
            Qt::QueuedConnection);
    }
    if (!active_ && test_image_.isEmpty()) {
        filled_ = false;
        return drop();
    }

    bool fresh = false;
    if (latest_id_ != 0 && (latest_id_ != presented_id_ || !filled_) &&
        (test_image_.isEmpty()
            ? im_linux_preview_present_latest()
            : im_linux_preview_present_nv12(
                reinterpret_cast<const std::uint8_t*>(test_image_.constData()),
                static_cast<std::uint64_t>(test_image_.size()),
                static_cast<std::uint32_t>(source_size_.width()),
                static_cast<std::uint32_t>(source_size_.height()))) == 0) {
        std::string error;
        if (!frame_->copy(error)) {
            report(QString::fromStdString(error));
            broken_ = true;
            return drop();
        }
        presented_id_ = latest_id_;
        filled_ = true;
        fresh = true;
        ++presented_;
        if (im_linux_preview_zero_copy() != 0) ++zero_copy_;
        if (!has_picture_) {
            QMetaObject::invokeMethod(this, [this] {
                if ((!active_ && test_image_.isEmpty()) || has_picture_) return;
                has_picture_ = true;
                emit hasPictureChanged();
            }, Qt::QueuedConnection);
        }
    }
    if (!filled_) return drop();

    if (!node) {
        node = new PictureNode;
        node->material_.setTexture(texture_.get());
        node->material_.setFiltering(QSGTexture::Linear);
        fresh = true;
    }
    shape(node->geometry_, fit(render_size_, size()), corner_radius_);
    node->markDirty(QSGNode::DirtyGeometry |
        (fresh ? QSGNode::DirtyMaterial : QSGNode::DirtyState{}));
    return node;
}

// Called on the GUI thread when the item leaves its window; the scene graph
// invalidation hook below does the actual release on the render thread.
void MirrorItem::releaseResources() {}

void MirrorItem::itemChange(ItemChange change, const ItemChangeData& value) {
    if (change == ItemSceneChange && value.window) {
        connect(value.window, &QQuickWindow::sceneGraphInvalidated, this, [this] {
            closePreview();
            announced_ready_ = false;
        }, Qt::DirectConnection);
    }
    if (change == ItemDevicePixelRatioHasChanged) update();
    QQuickItem::itemChange(change, value);
}
