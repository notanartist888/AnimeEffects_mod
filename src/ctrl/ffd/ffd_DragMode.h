#ifndef CTRL_FFD_DRAGMODE_H
#define CTRL_FFD_DRAGMODE_H

#include <vector>
#include "cmnd/BasicCommands.h"
#include "core/Project.h"
#include "ctrl/ffd/ffd_Target.h"
#include "ctrl/ffd/ffd_IMode.h"
#include "ctrl/ffd/ffd_MoveVertices.h"

namespace ctrl {
namespace ffd {

    class DragMode: public IMode {
    public:
        DragMode(core::Project& aProject, Targets& aTargets);
        virtual void updateParam(const FFDParam&);
        virtual bool updateCursor(const core::CameraInfo&, const core::AbstractCursor&);
        virtual void renderQt(const core::RenderInfo& aInfo, QPainter& aPainter);

    private:
        enum State { State_Idle, State_Drag, State_Miss };
        void clearState();
        bool executeFocusTask(const QVector2D& aPos);
        void beginSoftDrag();
        void updateSoftDrag(const QVector2D& aTotalDelta);

        core::Project& mProject;
        Targets& mTargets;
        FFDParam mParam;
        State mState;
        bool mFocusing;
        Target* mFocusTarget;
        int mFocusIndex;
        QVector2D mFocusPos;
        QVector2D mDragStartCursorPos;
        QVector2D mDragStartFocusPos;
        std::vector<gl::Vector3> mInitialPositions;
        std::vector<gl::Vector3> mWorkingPositions;
        std::vector<float> mVertexWeights;
        ffd::MoveVertices* mCommandRef;
    };

} // namespace ffd
} // namespace ctrl

#endif // CTRL_FFD_DRAGMODE_H
