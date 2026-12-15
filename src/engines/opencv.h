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

#ifndef OPENCV_H
#define OPENCV_H

#include <QObject>
#include <opencv2/opencv.hpp>

class OpenCV : public QObject
{
    Q_OBJECT

public:
    explicit OpenCV(QObject *parent = nullptr);
    void setIsStopped(bool value) { m_stopped = value; }
    QRectF normalizedRoi(int frameWidth, int frameHeight) const;
    QRectF normalizedIgnoreRoi(int frameWidth, int frameHeight) const;
    QRect roiFromNormalized(const QRectF &fractions, int frameWidth, int frameHeight) const;

signals:
    void currentOriginalFrame(const QImage &frame);
    void currentProcessedFrame(const QImage &frame);
    void currentProcessedMat(const cv::Mat &frame);

public slots:
    void setCurrentRoi(QRect currentRect);
    void setCurrentIgnoreRoi(QRect currentRect);
    void setCurrentFrameBuffer(uint32_t height, uint32_t width, void* data);

    // Blur
    void setBlurEnabled(int state);
    void setBlurType(int type);
    void setBlurSize(int ksize);
    void setSubtractBlur(int state);
    void setNormalizeBlur(int state);

    // Threshold
    void setThresholdMethod(bool checked);
    void setSimpleThresholdType(int type);
    void setThresholdValue(double thresh);
    void setOtsuEnabled(int state);
    void setAdaptiveThresholdType(int type);

private:
    bool m_stopped = false;

    cv::Rect m_roi;
    cv::Rect m_ignoreRoi;

    enum class BlurType {
        BOX_BLUR,
        GAUSSIAN_BLUR,
        MEDIAN_BLUR
    };

    enum ThresholdMethod {
        SIMPLE_THRESHOLD,
        ADAPTIVE_THRESHOLD
    };

    BlurType m_blurType = BlurType::BOX_BLUR;
    bool m_isBlur = false;
    int m_blurSize = 21;
    bool m_isBlurSubtract = true;
    bool m_isBlurNormalize = true;

    ThresholdMethod m_thresholdMethod = SIMPLE_THRESHOLD;
    int m_thresholdSimpleType = 0;
    int m_thresholdAdaptiveType = 0;
    bool m_isOtsu = false;
    double m_thresholdValue = 185;

    void applyBlur(cv::Mat &image);
    void applyThreshold(cv::Mat &image);

    struct LetterboxTransform {
        double scale;
        double offsetX;
        double offsetY;
    };
    static LetterboxTransform letterboxTransform(int frameWidth, int frameHeight);
    static QRectF normalizedOf(const cv::Rect &rect, const LetterboxTransform &t, int frameWidth, int frameHeight);
};
#endif // OPENCV_H
