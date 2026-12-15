    /******************************************************************************
        Copyright (C) 2025-2026 by Daniil Nabiulin

        This program is free software: you can redistribute it and/or modify
        it under the terms of the GNU General Public License as published by
        the Free Software Foundation, either version 3 of the License, or
        (at your option) any later version.

        This program is distributed in the hope that it will be useful,
        but WITHOUT ANY WARRANTY; without even the implied warranty of
        MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
        GNU General Public License for more details.

        You should have received a copy of the GNU General Public License
        along with this program.  If not, see <http://www.gnu.org/licenses/>.
    ******************************************************************************/

#include "regionselectorwindow.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>

RegionSelectorWindow::RegionSelectorWindow(QWidget *parent)
    : QLabel{parent}
{
    setMouseTracking(true);
    setAlignment(Qt::AlignmentFlag::AlignCenter);
    m_overlayColor = QColor(0,0,0,100);

    setAttribute(Qt::WA_TranslucentBackground, true);
    setWindowFlags(Qt::WindowStaysOnTopHint |
                   Qt::FramelessWindowHint
                   );
}

void RegionSelectorWindow::rescaleToImageRect(const QRect &newImageRect)
{
    if (m_rectBrush.isValid() && m_referenceImageRect.isValid()
        && m_referenceImageRect != newImageRect&& m_referenceImageRect.width() > 0
        && m_referenceImageRect.height() > 0) {

        const bool hadInner = !m_innerRectBrush.isEmpty() && m_rectBrush.width() > 0 && m_rectBrush.height() > 0;
        const qreal ifx = hadInner ? qreal(m_innerRectBrush.x() - m_rectBrush.x()) / m_rectBrush.width() : 0;
        const qreal ify = hadInner ? qreal(m_innerRectBrush.y() - m_rectBrush.y()) / m_rectBrush.height() : 0;
        const qreal ifw = hadInner ? qreal(m_innerRectBrush.width()) / m_rectBrush.width() : 0;
        const qreal ifh = hadInner ? qreal(m_innerRectBrush.height()) / m_rectBrush.height() : 0;

        const qreal fx = qreal(m_rectBrush.x() - m_referenceImageRect.x()) / m_referenceImageRect.width();
        const qreal fy = qreal(m_rectBrush.y() - m_referenceImageRect.y()) / m_referenceImageRect.height();
        const qreal fw = qreal(m_rectBrush.width()) / m_referenceImageRect.width();
        const qreal fh = qreal(m_rectBrush.height()) / m_referenceImageRect.height();

        QRect rescaled(newImageRect.x() + qRound(fx * newImageRect.width()),
                       newImageRect.y() + qRound(fy * newImageRect.height()),
                       qMax(1, qRound(fw * newImageRect.width())),
                       qMax(1, qRound(fh * newImageRect.height())));

        m_rectBrush = rescaled.intersected(newImageRect);

        if (m_rectBrush.width() < 1) m_rectBrush.setWidth(1);
        if (m_rectBrush.height() < 1) m_rectBrush.setHeight(1);

        if (hadInner) {
            m_innerRectBrush = QRect(
                m_rectBrush.x() + qRound(ifx * m_rectBrush.width()),
                m_rectBrush.y() + qRound(ify * m_rectBrush.height()),
                qMax(1, qRound(ifw * m_rectBrush.width())),
                qMax(1, qRound(ifh * m_rectBrush.height()))).intersected(m_rectBrush);
        }

        emit currentRoi(m_rectBrush);

        if (!m_innerRectBrush.isEmpty()) {
            emit currentInnerRoi(m_innerRectBrush);
        }
    }

    m_referenceImageRect = newImageRect;
}

void RegionSelectorWindow::showEvent(QShowEvent *event)
{
    activateWindow();

    qreal pixelRatio = this->devicePixelRatio();
    int scaledPixmapWidth = pixmap().width() / pixelRatio;
    int scaledPixmapHeight = pixmap().height() / pixelRatio;

    QRect screenGeometry = QApplication::primaryScreen()->geometry();
    int imageX = (screenGeometry.width() - scaledPixmapWidth) / 2;
    int imageY = (screenGeometry.height() - scaledPixmapHeight) / 2;

    rescaleToImageRect(QRect(imageX, imageY, scaledPixmapWidth, scaledPixmapHeight));
}

void RegionSelectorWindow::applyRoi(const QRect &roi)
{
    m_rectBrush = roi;

    emit currentRoi(m_rectBrush);
    if (!m_innerRectBrush.isEmpty()) {
        emit currentInnerRoi(m_innerRectBrush);
    }
    update();
}

void RegionSelectorWindow::applyInnerRoi(const QRect &inner)
{
    m_innerRectBrush = inner;
    emit currentInnerRoi(m_innerRectBrush);
    update();
}

void RegionSelectorWindow::updateRectBrush(int imageWidth, int imageHeight)
{
    if (!m_rectBrush.isEmpty()) {
        int imageX = (width() - imageWidth) / 2;
        int imageY = (height() - imageHeight) / 2;

        QRect parentRect = QRect(imageX, imageY, imageWidth, imageHeight);

        if (m_rectBrush.x() < parentRect.x()) {
            m_rectBrush.moveLeft(parentRect.x());
        }
        if (m_rectBrush.y() < parentRect.y()) {
            m_rectBrush.moveTop(parentRect.y());
        }
        if (m_rectBrush.right() > parentRect.right()) {
            m_rectBrush.setWidth(parentRect.right() - m_rectBrush.x());
        }
        if (m_rectBrush.bottom() > parentRect.bottom()) {
            m_rectBrush.setHeight(parentRect.bottom() - m_rectBrush.y());
        }
    }

    if (!m_innerRectBrush.isEmpty()) {
        if (m_innerRectBrush.x() < m_rectBrush.x()) {
            m_innerRectBrush.moveLeft(m_rectBrush.x());
        }
        if (m_innerRectBrush.y() < m_rectBrush.y()) {
            m_innerRectBrush.moveTop(m_rectBrush.y());
        }
        if (m_innerRectBrush.right() > m_rectBrush.right()) {
            m_innerRectBrush.setWidth(m_rectBrush.right() - m_innerRectBrush.x());
        }
        if (m_innerRectBrush.bottom() > m_rectBrush.bottom()) {
            m_innerRectBrush.setHeight(m_rectBrush.bottom() - m_innerRectBrush.y());
        }
    }
    emit currentRoi(m_rectBrush);
    if (!m_innerRectBrush.isEmpty()) {
        emit currentInnerRoi(m_innerRectBrush);
    }
    update();
}

void RegionSelectorWindow::paintEvent(QPaintEvent* event)
{
    QLabel::paintEvent(event);
    QPainter painter(this);

    const int handleSize = 5;
    qreal pixelRatio = this->devicePixelRatio();
    int scaledPixmapWidth = pixmap().width() / pixelRatio;
    int scaledPixmapHeight = pixmap().height() / pixelRatio;

    int imageX = (width() - scaledPixmapWidth) / 2;
    int imageY = (height() - scaledPixmapHeight) / 2;

    painter.fillRect(0, 0, width(), imageY, Qt::black);
    painter.fillRect(0, imageY, imageX, scaledPixmapHeight, Qt::black);
    painter.fillRect(imageX + scaledPixmapWidth, imageY, width() - imageX - scaledPixmapWidth, scaledPixmapHeight, Qt::black);
    painter.fillRect(0, imageY + scaledPixmapHeight, width(), height() - imageY - scaledPixmapHeight, Qt::black);

    if (m_rectBrush.isEmpty()) {
        painter.fillRect(this->rect(), m_overlayColor);
    } else {
        QRegion outerRegion(this->rect());
        QRegion innerRegion(m_rectBrush);
        QRegion transparentRegion = outerRegion.subtracted(innerRegion);

        painter.setClipRegion(transparentRegion);
        painter.fillRect(this->rect(), m_overlayColor);
        painter.setClipping(false);

        QPen pen(m_innerBrushActive ? Qt::gray : Qt::red, 2);
        painter.setPen(pen);
        painter.drawRect(m_rectBrush);

        if (!m_innerBrushActive) {
            painter.setBrush(Qt::red);
            painter.drawEllipse(m_rectBrush.topLeft(), handleSize, handleSize);
            painter.drawEllipse(m_rectBrush.topRight(), handleSize, handleSize);
            painter.drawEllipse(m_rectBrush.bottomLeft(), handleSize, handleSize);
            painter.drawEllipse(m_rectBrush.bottomRight(), handleSize, handleSize);

            painter.drawEllipse((m_rectBrush.topLeft() + m_rectBrush.topRight()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_rectBrush.bottomLeft() + m_rectBrush.bottomRight()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_rectBrush.topLeft() + m_rectBrush.bottomLeft()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_rectBrush.topRight() + m_rectBrush.bottomRight()) / 2, handleSize, handleSize);
        }

        if (!m_innerRectBrush.isEmpty()) {
            QPen innerPen(Qt::yellow, 2);
            painter.setPen(innerPen);
            painter.drawRect(m_innerRectBrush);
            painter.fillRect(m_innerRectBrush, Qt::black);
            painter.setBrush(Qt::yellow);
            painter.drawEllipse(m_innerRectBrush.topLeft(), handleSize, handleSize);
            painter.drawEllipse(m_innerRectBrush.topRight(), handleSize, handleSize);
            painter.drawEllipse(m_innerRectBrush.bottomLeft(), handleSize, handleSize);
            painter.drawEllipse(m_innerRectBrush.bottomRight(), handleSize, handleSize);

            painter.drawEllipse((m_innerRectBrush.topLeft() + m_innerRectBrush.topRight()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_innerRectBrush.bottomLeft() + m_innerRectBrush.bottomRight()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_innerRectBrush.topLeft() + m_innerRectBrush.bottomLeft()) / 2, handleSize, handleSize);
            painter.drawEllipse((m_innerRectBrush.topRight() + m_innerRectBrush.bottomRight()) / 2, handleSize, handleSize);
        }
    }

    const QString hint = tr("Esc - finish");
    const QFontMetrics metrics = painter.fontMetrics();
    constexpr int horizontalPadding = 10;
    constexpr int verticalPadding = 4;
    const int hintWidth = metrics.horizontalAdvance(hint) + 2 * horizontalPadding;
    const QRect hintRect((width() - hintWidth) / 2, 6, hintWidth, metrics.height() + 2 * verticalPadding);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 160));
    painter.drawRoundedRect(hintRect, 4, 4);
    painter.setPen(Qt::white);
    painter.drawText(hintRect, Qt::AlignCenter, hint);
}

void RegionSelectorWindow::mousePressEvent(QMouseEvent *event)
{
    QLabel::mousePressEvent(event);

    if (event->button() == Qt::LeftButton) {
        QPoint pos = event->pos();

        if (m_innerBrushActive && !m_rectBrush.isEmpty()) {
            m_resizeLeft = m_resizeRight = m_resizeTop = m_resizeBottom = false;

            const int margin = 10;

            if (pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= m_innerRectBrush.left() + margin &&
                pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= (m_innerRectBrush.bottom() + margin)) {
                m_resizeLeft = true;
                m_fixedCorner = m_innerRectBrush.topRight();
            }

            if (pos.x() >= m_innerRectBrush.right() - margin && pos.x() <= (m_innerRectBrush.right() + margin) &&
                pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= (m_innerRectBrush.bottom() + margin)) {
                m_fixedCorner = m_innerRectBrush.topLeft();
                m_resizeRight = true;
            }

            if (pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= m_innerRectBrush.top() + margin &&
                pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= (m_innerRectBrush.right() + margin)) {
                m_fixedCorner = m_innerRectBrush.bottomLeft();
                m_resizeTop = true;
            }

            if (pos.y() >= m_innerRectBrush.bottom() - margin && pos.y() <= (m_innerRectBrush.bottom() + margin) &&
                pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= (m_innerRectBrush.right() + margin)) {
                m_resizeBottom = true;
                m_fixedCorner = m_innerRectBrush.topLeft();
            }

            if (m_resizeLeft && m_resizeRight) {
                if (qAbs(pos.x() - m_innerRectBrush.left()) <= qAbs(pos.x() - m_innerRectBrush.right()))
                    m_resizeRight = false;
                else
                    m_resizeLeft = false;
            }
            if (m_resizeTop && m_resizeBottom) {
                if (qAbs(pos.y() - m_innerRectBrush.top()) <= qAbs(pos.y() - m_innerRectBrush.bottom()))
                    m_resizeBottom = false;
                else
                    m_resizeTop = false;
            }

            if (m_resizeLeft || m_resizeRight || m_resizeTop || m_resizeBottom) {
                m_isResizingInner = true;
                m_dragStartPosition = event->pos();
                updateCursorShape(pos);
                m_originalRect = m_innerRectBrush;
                return;
            }

            if (m_innerRectBrush.contains(event->pos())) {
                m_isMovingInner = true;
                m_dragStartPosition = event->pos() - m_innerRectBrush.topLeft();
                m_originalRect = m_innerRectBrush;
            } else {
                m_selectStart = event->pos();
                m_isPaintInner = true;
            }
        } else {
            m_resizeLeft = m_resizeRight = m_resizeTop = m_resizeBottom = false;

            const int margin = 10;

            if (pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= m_rectBrush.left() + margin &&
                pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= (m_rectBrush.bottom() + margin)) {
                m_resizeLeft = true;
                m_fixedCorner = m_rectBrush.topRight();
            }

            if (pos.x() >= m_rectBrush.right() - margin && pos.x() <= (m_rectBrush.right() + margin) &&
                pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= (m_rectBrush.bottom() + margin)) {
                m_fixedCorner = m_rectBrush.topLeft();
                m_resizeRight = true;
            }

            if (pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= m_rectBrush.top() + margin &&
                pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= (m_rectBrush.right() + margin)) {
                m_fixedCorner = m_rectBrush.bottomLeft();
                m_resizeTop = true;
            }

            if (pos.y() >= m_rectBrush.bottom() - margin && pos.y() <= (m_rectBrush.bottom() + margin) &&
                pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= (m_rectBrush.right() + margin)) {
                m_resizeBottom = true;
                m_fixedCorner = m_rectBrush.topLeft();
            }

            if (m_resizeLeft && m_resizeRight) {
                if (qAbs(pos.x() - m_rectBrush.left()) <= qAbs(pos.x() - m_rectBrush.right()))
                    m_resizeRight = false;
                else
                    m_resizeLeft = false;
            }
            if (m_resizeTop && m_resizeBottom) {
                if (qAbs(pos.y() - m_rectBrush.top()) <= qAbs(pos.y() - m_rectBrush.bottom()))
                    m_resizeBottom = false;
                else
                    m_resizeTop = false;
            }

            if (m_resizeLeft || m_resizeRight || m_resizeTop || m_resizeBottom) {
                m_isResizing = true;
                m_dragStartPosition = event->pos();
                updateCursorShape(pos);
                m_originalRect = m_rectBrush;
                return;
            }

            if (m_rectBrush.contains(event->pos())) {
                m_isMoving = true;
                m_dragStartPosition = event->pos() - m_rectBrush.topLeft();
                m_originalRect = m_rectBrush;
            } else {
                m_selectStart = event->pos();
                m_isPaint = true;
            }
        }
        update();
    }
}

void RegionSelectorWindow::mouseMoveEvent(QMouseEvent *event)
{
    qreal pixelRatio = this->devicePixelRatio();
    int scaledPixmapWidth = pixmap().width() / pixelRatio;
    int scaledPixmapHeight = pixmap().height() / pixelRatio;

    int imageX = (width() - scaledPixmapWidth) / 2;
    int imageY = (height() - scaledPixmapHeight) / 2;

    QPoint pixmapPos = event->pos() - QPoint(imageX, imageY);
    bool isInsidePixmap = !pixmap().isNull() &&
                          pixmapPos.x() >= 0 && pixmapPos.y() >= 0 &&
                          pixmapPos.x() <= scaledPixmapWidth &&
                          pixmapPos.y() <= scaledPixmapHeight;

    if (m_innerBrushActive && !m_rectBrush.isEmpty()) {
        QRect parentRect = m_rectBrush;

        if (m_isPaintInner) {
            m_selectEnd = event->pos();
            QRect newRect = QRect(m_selectStart, m_selectEnd).normalized();
            int left = qBound(parentRect.left(), newRect.left(), parentRect.right());
            int top = qBound(parentRect.top(), newRect.top(), parentRect.bottom());
            int right = qBound(parentRect.left(), newRect.right(), parentRect.right());
            int bottom = qBound(parentRect.top(), newRect.bottom(), parentRect.bottom());

            newRect = QRect(QPoint(left, top), QPoint(right, bottom)).normalized();

            if (newRect.width() < 1) {
                newRect.setWidth(1);
            }
            if (newRect.height() < 1) {
                newRect.setHeight(1);
            }
            m_innerRectBrush = newRect;
        }

        if (m_isResizingInner) {
            QPoint delta = event->pos() - m_dragStartPosition;
            QRect newRect = m_originalRect;

            if (m_resizeLeft) {
                newRect.setLeft(qMax(parentRect.left(), qMin(parentRect.right(), m_originalRect.left() + delta.x())));
                newRect = newRect.normalized();
            }

            if (m_resizeRight) {
                newRect.setRight(qMin(parentRect.right(), qMax(parentRect.left(), m_originalRect.right() + delta.x())));
                newRect = newRect.normalized();
            }

            if (m_resizeTop) {
                newRect.setTop(qMax(parentRect.top(), qMin(parentRect.bottom(), m_originalRect.top() + delta.y())));
                newRect = newRect.normalized();
            }

            if (m_resizeBottom) {
                newRect.setBottom(qMin(parentRect.bottom(), qMax(parentRect.top(), m_originalRect.bottom() + delta.y())));
                newRect = newRect.normalized();
            }
            m_innerRectBrush = newRect;
        }

        if (m_isMovingInner) {
            QPoint newPos = event->pos() - m_dragStartPosition;
            newPos.setX(qMax(parentRect.left(), qMin(parentRect.right() - m_innerRectBrush.width() + 1, newPos.x())));
            newPos.setY(qMax(parentRect.top(), qMin(parentRect.bottom() - m_innerRectBrush.height() + 1, newPos.y())));
            m_innerRectBrush.moveTopLeft(newPos);
        }
    } else {
        if (m_isPaint && isInsidePixmap) {
            m_selectEnd = event->pos();
            QRect newRect = QRect(m_selectStart, m_selectEnd).normalized();
            QRect parentRect = QRect(imageX, imageY, scaledPixmapWidth, scaledPixmapHeight);

            newRect = newRect.intersected(parentRect);

            if (newRect.width() < 1) {
                newRect.setWidth(1);
            }
            if (newRect.height() < 1) {
                newRect.setHeight(1);
            }
            m_rectBrush = newRect;
        }

        if (m_isResizing) {
            QPoint delta = event->pos() - m_dragStartPosition;
            QRect newRect = m_originalRect;
            QRect parentRect = QRect(imageX, imageY, scaledPixmapWidth, scaledPixmapHeight);

            if (m_resizeLeft) {
                newRect.setLeft(qMax(imageX, qMin(parentRect.width(), m_originalRect.left() + delta.x())));
                newRect = newRect.normalized();
            }

            if (m_resizeRight) {
                newRect.setRight(qMin(imageX + parentRect.width(), qMax(imageX, m_originalRect.right() + delta.x())));
                newRect = newRect.normalized();
            }

            if (m_resizeTop) {
                newRect.setTop(qMax(imageY, qMin(imageY + parentRect.height(), m_originalRect.top() + delta.y())));
                newRect = newRect.normalized();
            }

            if (m_resizeBottom) {
                newRect.setBottom(qMin(imageY + parentRect.height(), qMax(imageY, m_originalRect.bottom() + delta.y())));
                newRect = newRect.normalized();
            }
            m_rectBrush = newRect;
        }

        if (m_isMoving) {
            QPoint newPos = event->pos() - m_dragStartPosition;
            QRect parentRect = QRect(imageX, imageY, scaledPixmapWidth, scaledPixmapHeight);

            newPos.setX(qMax(imageX, qMin(imageX + parentRect.width() - m_rectBrush.width(), newPos.x())));
            newPos.setY(qMax(imageY, qMin(imageY + parentRect.height() - m_rectBrush.height(), newPos.y())));
            m_rectBrush.moveTopLeft(newPos);
        }
    }
    updateCursorShape(event->pos());
    update();
}

void RegionSelectorWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_innerBrushActive) {
        m_isPaintInner = false;
        if (m_isResizingInner) m_isResizingInner = false;
        if (m_isMovingInner) m_isMovingInner = false;
    } else {
        m_isPaint = false;
        if (m_isResizing) m_isResizing = false;
        if (m_isMoving) m_isMoving = false;
    }
    emit currentRoi(m_rectBrush);

    if (!m_innerRectBrush.isEmpty()) {
        emit currentInnerRoi(m_innerRectBrush);
    }
}

void RegionSelectorWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit hideRequested();
    } else {
        QWidget::keyPressEvent(event);
    }
}

void RegionSelectorWindow::updateCursorShape(const QPoint& pos)
{
    const int margin = 10;

    if (m_innerBrushActive && !m_innerRectBrush.isEmpty()) {
        bool left = (pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= m_innerRectBrush.left() + margin &&
                     pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= (m_innerRectBrush.bottom() + margin));

        bool right = (pos.x() >= m_innerRectBrush.right() - margin && pos.x() <= (m_innerRectBrush.right() + margin) &&
                      pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= (m_innerRectBrush.bottom() + margin));

        bool top = (pos.y() >= (m_innerRectBrush.top() - margin) && pos.y() <= m_innerRectBrush.top() + margin &&
                    pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= (m_innerRectBrush.right() + margin));

        bool bottom = (pos.y() >= m_innerRectBrush.bottom() - margin && pos.y() <= (m_innerRectBrush.bottom() + margin) &&
                       pos.x() >= (m_innerRectBrush.left() - margin) && pos.x() <= (m_innerRectBrush.right() + margin));

        if ((left && top) || (right && bottom)) {
            setCursor(Qt::SizeFDiagCursor);
        }
        else if ((right && top) || (left && bottom)) {
            setCursor(Qt::SizeBDiagCursor);
        }
        else if (left || right) {
            setCursor(Qt::SizeHorCursor);
        }
        else if (top || bottom) {
            setCursor(Qt::SizeVerCursor);
        }
        else if (m_isMovingInner) {
            setCursor(Qt::OpenHandCursor);
        }
        else if (!m_innerRectBrush.contains(pos)) {
            setCursor(Qt::CrossCursor);
        }
        else {
            setCursor(Qt::ArrowCursor);
        }
    } else if (!m_innerBrushActive && !m_rectBrush.isEmpty()) {
        bool left = (pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= m_rectBrush.left() + margin &&
                     pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= (m_rectBrush.bottom() + margin));

        bool right = (pos.x() >= m_rectBrush.right() - margin && pos.x() <= (m_rectBrush.right() + margin) &&
                      pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= (m_rectBrush.bottom() + margin));

        bool top = (pos.y() >= (m_rectBrush.top() - margin) && pos.y() <= m_rectBrush.top() + margin &&
                    pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= (m_rectBrush.right() + margin));

        bool bottom = (pos.y() >= m_rectBrush.bottom() - margin && pos.y() <= (m_rectBrush.bottom() + margin) &&
                       pos.x() >= (m_rectBrush.left() - margin) && pos.x() <= (m_rectBrush.right() + margin));

        if ((left && top) || (right && bottom)) {
            setCursor(Qt::SizeFDiagCursor);
        }
        else if ((right && top) || (left && bottom)) {
            setCursor(Qt::SizeBDiagCursor);
        }
        else if (left || right) {
            setCursor(Qt::SizeHorCursor);
        }
        else if (top || bottom) {
            setCursor(Qt::SizeVerCursor);
        }
        else if (m_isMoving) {
            setCursor(Qt::OpenHandCursor);
        }
        else if (!m_rectBrush.contains(pos)) {
            setCursor(Qt::CrossCursor);
        }
        else {
            setCursor(Qt::ArrowCursor);
        }
    } else {
        setCursor(Qt::CrossCursor);
    }
}
