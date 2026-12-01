#include <cmath>
#include <algorithm>
#include "cmnd/ScopedMacro.h"
#include "cmnd/BasicCommands.h"
#include "gl/Global.h"
#include "ctrl/TimeLineUtil.h"
#include "ctrl/CmndName.h"
#include "ctrl/ffd/ffd_DragMode.h"

namespace {
static const float kFocusRadius = 5.0f;
static const float kMinFocusRadius = 1.0f;
static const float kPi = 3.14159265358979323846f;
} // namespace

using namespace core;

namespace ctrl {
namespace ffd {

    //-------------------------------------------------------------------------------------------------
    DragMode::DragMode(core::Project& aProject, Targets& aTargets):
        mProject(aProject),
        mTargets(aTargets),
        mParam(),
        mState(State_Idle),
        mFocusing(false),
        mFocusTarget(nullptr),
        mFocusIndex(-1),
        mFocusPos(),
        mDragStartCursorPos(),
        mDragStartFocusPos(),
        mInitialPositions(),
        mWorkingPositions(),
        mVertexWeights(),
        mCommandRef(nullptr) {}

    void DragMode::updateParam(const FFDParam& aParam) { mParam = aParam; }

    bool DragMode::updateCursor(const core::CameraInfo& aCamera, const core::AbstractCursor& aCursor) {
        bool modified = false;
        auto prevFocus = mFocusing;
        auto prevFocusPos = mFocusPos;

        {
            auto rawRadius = aCamera.toWorldLength(kFocusRadius);
            auto addRadius = std::max(0.0f, 0.2f * (kFocusRadius - rawRadius));
            mParam.focusRadius = std::max(kMinFocusRadius, rawRadius) + addRadius;
        }

        if (mState == State_Idle) {
            mFocusing = executeFocusTask(aCursor.worldPos());

            if (aCursor.emitsLeftPressedEvent()) {
                if (mFocusing && mFocusTarget) {
                    mState = State_Drag;
                    mDragStartCursorPos = aCursor.worldPos();
                    mDragStartFocusPos = mFocusPos;
                    beginSoftDrag();
                } else {
                    mState = State_Miss;
                }
            }
        } else if (mState == State_Drag) {
            if (mFocusTarget) {
                const QVector2D totalDelta = aCursor.worldPos() - mDragStartCursorPos;
                updateSoftDrag(totalDelta);
                mFocusPos = mDragStartFocusPos + totalDelta;
                modified = true;
            }

            if (aCursor.emitsLeftReleasedEvent()) {
                mState = State_Idle;
                clearState();
            }
        } else if (mState == State_Miss) {
            if (aCursor.emitsLeftReleasedEvent()) {
                mState = State_Idle;
                clearState();
            }
        }

        return modified || (mFocusing != prevFocus) || (mFocusPos != prevFocusPos);
    }

    void DragMode::clearState() {
        mFocusing = false;
        mFocusTarget = nullptr;
        mFocusIndex = -1;
        mFocusPos = QVector2D();
        mDragStartCursorPos = QVector2D();
        mDragStartFocusPos = QVector2D();
        mInitialPositions.clear();
        mWorkingPositions.clear();
        mVertexWeights.clear();
        mCommandRef = nullptr;
    }

    bool DragMode::executeFocusTask(const QVector2D& aPos) {
        gl::Global::makeCurrent();

        for (int i = 0; i < mTargets.size(); ++i) {
            auto task = mTargets[i]->task.data();
            ObjectNode* node = mTargets[i]->node;
            LayerMesh* mesh = mTargets[i]->keyOwner.getParentMesh(node);
            ffd::KeyOwner& owner = mTargets[i]->keyOwner;
            FFDKey* key = owner.key;
            XC_PTR_ASSERT(node);
            XC_PTR_ASSERT(mesh);
            XC_PTR_ASSERT(key);
            XC_ASSERT(mesh->vertexCount() == key->data().count());

            task->setType(Task::Type_Focuser);
            task->writeSrc(node->timeLine()->current(), key->data().positions(), *mesh, mParam);
            task->setBrush(aPos, QVector2D());
            task->request();
        }

        bool found = false;
        for (int i = 0; i < mTargets.size(); ++i) {
            ffd::Task* task = mTargets[i]->task.data();
            task->finish();

            if (!found) {
                auto focusIndex = task->focusIndex();
                if (focusIndex >= 0) {
                    mFocusTarget = mTargets[i];
                    mFocusIndex = focusIndex;
                    mFocusPos = (task->dstMesh())[focusIndex].pos2D();
                    found = true;
                }
            }
        }
        return found;
    }

    void DragMode::beginSoftDrag() {
        XC_PTR_ASSERT(mFocusTarget);
        FFDKey* key = mFocusTarget->keyOwner.key;
        XC_PTR_ASSERT(key);

        const int count = key->data().count();
        const gl::Vector3* srcPositions = key->data().positions();

        mInitialPositions.resize(count);
        mWorkingPositions.resize(count);
        mVertexWeights.resize(count, 0.0f);

        for (int i = 0; i < count; ++i) {
            mInitialPositions[i] = srcPositions[i];
            mWorkingPositions[i] = srcPositions[i];
        }

        const float radius = mParam.radius;
        const float exponent = std::max(0.25f, 2.0f - mParam.pressure * 1.5f);
        const QVector2D center(
            mInitialPositions[mFocusIndex].x,
            mInitialPositions[mFocusIndex].y
        );

        for (int i = 0; i < count; ++i) {
            if (i == mFocusIndex) {
                mVertexWeights[i] = 1.0f;
                continue;
            }
            if (radius <= 0.0f) {
                mVertexWeights[i] = 0.0f;
                continue;
            }

            const QVector2D pos(mInitialPositions[i].x, mInitialPositions[i].y);
            const float dist = (pos - center).length();

            if (dist < radius) {
                const float normalized = dist / radius;
                const float smooth = 0.5f * (1.0f + std::cos(kPi * normalized));
                mVertexWeights[i] = std::pow(smooth, exponent);
            } else {
                mVertexWeights[i] = 0.0f;
            }
        }
    }

    void DragMode::updateSoftDrag(const QVector2D& aTotalDelta) {
        static const size_t kCopySize = 1024;
        XC_PTR_ASSERT(mFocusTarget);

        const int count = static_cast<int>(mInitialPositions.size());
        if (count == 0) return;

        for (int i = 0; i < count; ++i) {
            const float w = mVertexWeights[i];
            mWorkingPositions[i] = gl::Vector3::make(
                mInitialPositions[i].x + aTotalDelta.x() * w,
                mInitialPositions[i].y + aTotalDelta.y() * w,
                mInitialPositions[i].z
            );
        }

        cmnd::Stack& stack = mProject.commandStack();
        const int frame = mProject.animator().currentFrame().get();

        auto ownsKey = mFocusTarget->keyOwner.owns();
        auto node = mFocusTarget->node;
        auto timeLine = node->timeLine();
        XC_PTR_ASSERT(timeLine);
        auto key = mFocusTarget->keyOwner.key;

        if (!mCommandRef || !stack.isModifiable(mCommandRef)) {
            cmnd::ScopedMacro macro(stack, CmndName::tr("Soft drag FFD vertices"));

            auto notifier = new TimeLineUtil::Notifier(mProject);
            macro.grabListener(notifier);
            notifier->event().setType(ownsKey ? TimeLineEvent::Type_PushKey : TimeLineEvent::Type_ChangeKeyValue);
            notifier->event().pushTarget(*node, TimeKeyType_FFD, frame);

            if (ownsKey) {
                mFocusTarget->keyOwner.pushOwnsKey(stack, *timeLine, frame);
            }

            mCommandRef = new ffd::MoveVertices();
            mCommandRef->push(
                new cmnd::AssignMemory(key->data().positions(), mWorkingPositions.data(), count, kCopySize)
            );
            stack.push(mCommandRef);
        } else {
            auto assign = mCommandRef->assign(0);
            assign->modifyValue(mWorkingPositions.data());

            TimeLineEvent event;
            event.setType(TimeLineEvent::Type_ChangeKeyValue);
            event.pushTarget(*node, TimeKeyType_FFD, frame);
            mProject.onTimeLineModified(event, false);
        }
    }

    void DragMode::renderQt(const core::RenderInfo& aInfo, QPainter& aPainter) {
        if (mFocusing) {
            const QVector2D center = aInfo.camera.toScreenPos(mFocusPos);

            if (mParam.radius > 0.0f) {
                const float screenRadius = aInfo.camera.toScreenLength(mParam.radius);
                aPainter.setPen(QPen(QColor(100, 180, 255, 160), 1.2f, Qt::DashLine));
                aPainter.setBrush(Qt::NoBrush);
                aPainter.drawEllipse(center.toPointF(), screenRadius, screenRadius);
            }

            aPainter.setPen(QPen(QColor(255, 255, 255, 255), 1.0f));
            aPainter.setBrush(QColor(64, 64, 255, 255));
            aPainter.drawEllipse(center.toPointF(), kFocusRadius, kFocusRadius);
        }
    }

} // namespace ffd
} // namespace ctrl
