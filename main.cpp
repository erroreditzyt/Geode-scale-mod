#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/GJScaleControl.hpp>

#include <algorithm>
#include <optional>
#include <unordered_map>

using namespace geode::prelude;

namespace {
    // Which part of the selection stays still while scaling.
    // Low = left/bottom, Middle = normal GD scaling, High = right/top.
    enum Hold { Low = 0, Middle = 1, High = 2 };

    constexpr auto HOLD_X = "hold-x";
    constexpr auto HOLD_Y = "hold-y";

    int getHold(char const* key) {
        return std::clamp(Mod::get()->getSavedValue<int>(key, Low), 0, 2);
    }

    // The object's box in its own unscaled space. Solid blocks use their hitbox
    // size so held edges stay exactly on the grid; everything else uses its sprite.
    CCRect localBox(GameObject* obj) {
        auto full = obj->getContentSize();
        auto size = full;
        if (obj->m_objectType == GameObjectType::Solid && obj->m_width > 0.f && obj->m_height > 0.f) {
            size = CCSize(obj->m_width, obj->m_height);
        }
        return CCRect(
            (full.width - size.width) / 2.f, (full.height - size.height) / 2.f,
            size.width, size.height
        );
    }

    std::optional<CCPoint> heldPoint(CCArray* objects) {
        if (!objects || objects->count() == 0) return std::nullopt;

        float const ax = getHold(HOLD_X) / 2.f;
        float const ay = getHold(HOLD_Y) / 2.f;

        // One object: hold its own side, so this also works when it is rotated.
        if (objects->count() == 1) {
            auto obj = static_cast<GameObject*>(objects->objectAtIndex(0));
            auto box = localBox(obj);
            return CCPointApplyAffineTransform(
                CCPoint(box.origin.x + box.size.width * ax, box.origin.y + box.size.height * ay),
                obj->nodeToParentTransform()
            );
        }

        // Several objects: hold a side of the box around all of them.
        bool first = true;
        float minX = 0.f, minY = 0.f, maxX = 0.f, maxY = 0.f;
        for (auto obj : CCArrayExt<GameObject*>(objects)) {
            auto box = CCRectApplyAffineTransform(localBox(obj), obj->nodeToParentTransform());
            if (first) {
                minX = box.getMinX(); maxX = box.getMaxX();
                minY = box.getMinY(); maxY = box.getMaxY();
                first = false;
                continue;
            }
            minX = std::min(minX, box.getMinX());
            maxX = std::max(maxX, box.getMaxX());
            minY = std::min(minY, box.getMinY());
            maxY = std::max(maxY, box.getMaxY());
        }
        return CCPoint(minX + (maxX - minX) * ax, minY + (maxY - minY) * ay);
    }
}

class $modify(OneSideEditorUI, EditorUI) {
    // Let GD scale normally, then slide the selection back so the held side
    // ends up exactly where it was.
    template <class Func>
    void scaleHeld(Func&& scale) {
        if (getHold(HOLD_X) == Middle && getHold(HOLD_Y) == Middle) return scale();

        auto before = heldPoint(this->getSelectedObjects());
        scale();
        auto objects = this->getSelectedObjects();
        auto after = heldPoint(objects);
        if (!before || !after) return;

        CCPoint offset(before->x - after->x, before->y - after->y);
        if (offset.x == 0.f && offset.y == 0.f) return;
        for (auto obj : CCArrayExt<GameObject*>(objects)) {
            this->moveObject(obj, offset);
        }
    }

    $override
    void scaleXChanged(float scaleX, bool lock) {
        this->scaleHeld([&] { EditorUI::scaleXChanged(scaleX, lock); });
    }

    $override
    void scaleYChanged(float scaleY, bool lock) {
        this->scaleHeld([&] { EditorUI::scaleYChanged(scaleY, lock); });
    }

    $override
    void scaleXYChanged(float scaleX, float scaleY, bool lock) {
        this->scaleHeld([&] { EditorUI::scaleXYChanged(scaleX, scaleY, lock); });
    }
};

class $modify(OneSideScaleControl, GJScaleControl) {
    struct Fields {
        CCMenu* menu = nullptr;
        ButtonSprite* spriteX = nullptr;
        ButtonSprite* spriteY = nullptr;
    };

    void refreshText() {
        static constexpr char const* X_TEXT[] = { "Hold: Left", "X: Center", "Hold: Right" };
        static constexpr char const* Y_TEXT[] = { "Hold: Bottom", "Y: Center", "Hold: Top" };
        m_fields->spriteX->setString(X_TEXT[getHold(HOLD_X)]);
        m_fields->spriteY->setString(Y_TEXT[getHold(HOLD_Y)]);
    }

    void onHold(CCObject* sender) {
        auto key = sender->getTag() == 0 ? HOLD_X : HOLD_Y;
        Mod::get()->setSavedValue<int>(key, (getHold(key) + 1) % 3);
        this->refreshText();
    }

    $override
    bool init() {
        if (!GJScaleControl::init()) return false;

        auto menu = CCMenu::create();
        menu->setID("hold-menu"_spr);
        if (m_controlMenu) menu->setTouchPriority(m_controlMenu->getTouchPriority());

        auto add = [&](int tag, float x, char const* id) {
            auto sprite = ButtonSprite::create("Hold: Bottom", 90, true, "bigFont.fnt", "GJ_button_04.png", 24.f, .5f);
            sprite->setScale(.7f);
            auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(OneSideScaleControl::onHold));
            button->setTag(tag);
            button->setPosition({ x, 0.f });
            button->setID(id);
            menu->addChild(button);
            return sprite;
        };
        m_fields->spriteX = add(0, -40.f, "hold-x-button"_spr);
        m_fields->spriteY = add(1, 40.f, "hold-y-button"_spr);
        m_fields->menu = menu;

        this->addChild(menu, 10);
        this->refreshText();
        this->placeMenu();
        return true;
    }

    // Sit just above whichever sliders and labels are showing right now.
    void placeMenu() {
        auto menu = m_fields->menu;
        if (!menu) return;
        float top = 0.f;
        for (CCNode* node : std::initializer_list<CCNode*>{
            m_sliderX, m_sliderY, m_sliderXY, m_scaleXLabel, m_scaleYLabel, m_scaleLabel
        }) {
            if (node && node->isVisible()) top = std::max(top, node->getPositionY());
        }
        menu->setPosition({ m_sliderX ? m_sliderX->getPositionX() : 0.f, top + 28.f });
    }

    $override
    void loadValues(GameObject* object, CCArray* objects, std::unordered_map<int, GameObjectEditorState>& states) {
        GJScaleControl::loadValues(object, objects, states);
        this->placeMenu();
    }
};
