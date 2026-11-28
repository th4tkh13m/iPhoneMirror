// SPDX-License-Identifier: GPL-3.0-only
//
// The live picture. Core renders each new frame at the size the item occupies on
// screen, so scaling happens once, in libplacebo.

#pragma once

#include <QElapsedTimer>
#include <QQuickItem>
#include <QSize>
#include <QTimer>

#include <atomic>
#include <memory>

class QSGTexture;
class VulkanFrame;

// Not final: the QML engine derives from registered types.
class MirrorItem : public QQuickItem {
    Q_OBJECT
    // Set while a capture session is delivering; nothing is touched otherwise.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(qreal cornerRadius READ cornerRadius WRITE setCornerRadius
        NOTIFY cornerRadiusChanged)
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY sourceSizeChanged)
    Q_PROPERTY(bool hasPicture READ hasPicture NOTIFY hasPictureChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    explicit MirrorItem(QQuickItem* parent = nullptr);
    ~MirrorItem() override;

    [[nodiscard]] bool active() const noexcept { return active_; }
    void setActive(bool active);
    [[nodiscard]] qreal cornerRadius() const noexcept { return corner_radius_; }
    void setCornerRadius(qreal radius);
    [[nodiscard]] QSize sourceSize() const noexcept { return source_size_; }
    [[nodiscard]] bool hasPicture() const noexcept { return has_picture_; }
    [[nodiscard]] QString error() const { return error_; }
    // Shows a raw NV12 file instead of a capture session, to check the display
    // path without a device.
    bool setTestImage(const QString& path, const QSize& size);
    // Where the picture sits, in item coordinates; empty without a picture.
    Q_INVOKABLE QRectF pictureRect() const;

    [[nodiscard]] quint64 presentedFrames() const noexcept { return presented_; }
    [[nodiscard]] quint64 zeroCopyFrames() const noexcept { return zero_copy_; }
    [[nodiscard]] QSize renderSize() const noexcept { return render_size_; }

signals:
    void activeChanged();
    void cornerRadiusChanged();
    void sourceSizeChanged();
    void hasPictureChanged();
    void errorChanged();
    // The window's Vulkan device is known and Core renders on the same one, so a
    // capture session started now decodes there too.
    void graphicsReady();

protected:
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;
    void releaseResources() override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    void poll();
    [[nodiscard]] QSize desiredRenderSize() const;
    // Render thread only.
    bool openPreview(const QSize& size);
    void closePreview();
    void report(const QString& message);

    QTimer timer_;
    QByteArray test_image_;
    bool active_{};
    qreal corner_radius_{};
    QSize source_size_;
    bool has_picture_{};
    QString error_;

    // Written by poll() on the GUI thread, read during scene graph sync, while
    // that thread is blocked.
    qint64 latest_id_{};
    QSize wanted_size_;
    QElapsedTimer wanted_since_;
    bool resize_due_{};

    // Render thread state.
    std::unique_ptr<VulkanFrame> frame_;
    std::unique_ptr<QSGTexture> texture_;
    QSize render_size_;
    qint64 presented_id_{};
    bool filled_{};
    bool announced_ready_{};
    bool broken_{};
    quint64 presented_{};
    quint64 zero_copy_{};
};
