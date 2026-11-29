/*
 * The Wii U's form controls: Adwaita's, with check boxes, radio buttons, push buttons, the arrow of
 * a <select> whose box CSS draws, and a search field's clear button drawn from SkinWiiU's art while
 * the app has handed the engine a skin.
 */

#pragma once

#include "ControlFactory.h"

namespace WebCore {

class ControlFactoryWiiU final : public ControlFactory {
public:
    ControlFactoryWiiU();

private:
#if ENABLE(APPLE_PAY)
    std::unique_ptr<PlatformControl> createPlatformApplePayButton(ApplePayButtonPart&) final;
#endif
    std::unique_ptr<PlatformControl> createPlatformButton(ButtonPart&) final;
    std::unique_ptr<PlatformControl> createPlatformColorWell(ColorWellPart&) final;
#if ENABLE(SERVICE_CONTROLS)
    std::unique_ptr<PlatformControl> createPlatformImageControlsButton(ImageControlsButtonPart&) final;
#endif
    std::unique_ptr<PlatformControl> createPlatformInnerSpinButton(InnerSpinButtonPart&) final;
    std::unique_ptr<PlatformControl> createPlatformMenuList(MenuListPart&) final;
    std::unique_ptr<PlatformControl> createPlatformMenuListButton(MenuListButtonPart&) final;
    std::unique_ptr<PlatformControl> createPlatformMeter(MeterPart&) final;
    std::unique_ptr<PlatformControl> createPlatformProgressBar(ProgressBarPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSearchField(SearchFieldPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSearchFieldCancelButton(SearchFieldCancelButtonPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSearchFieldResults(SearchFieldResultsPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSliderThumb(SliderThumbPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSliderTrack(SliderTrackPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSwitchThumb(SwitchThumbPart&) final;
    std::unique_ptr<PlatformControl> createPlatformSwitchTrack(SwitchTrackPart&) final;
    std::unique_ptr<PlatformControl> createPlatformTextArea(TextAreaPart&) final;
    std::unique_ptr<PlatformControl> createPlatformTextField(TextFieldPart&) final;
    std::unique_ptr<PlatformControl> createPlatformToggleButton(ToggleButtonPart&) final;

    Ref<ControlFactory> m_adwaita;
};

} // namespace WebCore
