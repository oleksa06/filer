#include "imageitem.h"

#include <QQuickWindow>
#include <QSGImageNode>

ImageItem::ImageItem(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents); }

void ImageItem::setImage(const QImage& image) {
    if (image.cacheKey() == image_.cacheKey()) return;
    image_ = image;
    dirty_ = true;
    update();
    emit imageChanged();
}

QSGNode* ImageItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    auto* node = static_cast<QSGImageNode*>(old);
    if (image_.isNull() || width() <= 0 || height() <= 0) {
        delete node;
        dirty_ = true;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
        dirty_ = true;
    }
    if (dirty_) {
        node->setTexture(window()->createTextureFromImage(image_, QQuickWindow::TextureHasMipmaps));
        dirty_ = false;
    }
    node->setFiltering(QSGTexture::Linear);
    node->setMipmapFiltering(QSGTexture::Linear);
    node->setRect(boundingRect());
    return node;
}
