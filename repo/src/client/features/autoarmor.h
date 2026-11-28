#pragma once

#include <jni.h>

#include <string>
#include <vector>

#include "client/modules/module.h"

namespace vp::features {

// AutoArmor: compares worn armour against inventory candidates by material tier
// and equips anything strictly better with SlotActionType.SWAP clicks against
// the always-present PlayerScreenHandler (sync id read from the handler, never
// by opening a screen). Skips entirely while any screen is open, because slot
// numbering changes underneath it.
class AutoArmor final : public client::Module {
public:
    AutoArmor();

    void onEnable(JNIEnv* env) override;
    void onDisable(JNIEnv* env) override;
    void onTick(JNIEnv* env) override;
    bool hasSettings() const override { return true; }
    void drawSettings() override;

private:
    struct Piece {
        std::string id;
        jobject item = nullptr;
        int slot = 0;   // 5 helmet .. 8 boots
        int score = 0;
    };

    bool resolveIds(JNIEnv* env);
    void rebuildPieces(JNIEnv* env);
    void releasePieces(JNIEnv* env);
    int scoreOf(JNIEnv* env, jobject stack, int slot) const;


    std::vector<Piece> pieces_;
    int cooldown_ = 0;
    int swaps_ = 0;
    std::string status_;
};

} // namespace vp::features
