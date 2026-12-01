cmake_minimum_required(VERSION 3.22)

project(kadunce_native VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(ECM 6.26 REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
install(FILES ../assets/co.goodinput.kadunce-logo.png
    DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/512x512/apps)
# The kwinrc [Effect-kadunce] keys this build reads, for a settings program.
install(FILES settings-keys DESTINATION ${KDE_INSTALL_DATADIR}/kadunce)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)

find_package(Qt6 6.10 REQUIRED COMPONENTS Core DBus Gui GuiPrivate Widgets Quick)
find_package(KF6 6.26 REQUIRED COMPONENTS CoreAddons GlobalAccel Config Service I18n)

# The plugin asks the kadunce catalog for its words: KWin never loads a
# plugin's Qt translations.
add_compile_definitions(TRANSLATION_DOMAIN="kadunce")
find_package(KWin 6.7 REQUIRED COMPONENTS kwineffects)
find_package(KDecoration3 REQUIRED)
find_package(XCB REQUIRED COMPONENTS XCB)

kcoreaddons_add_plugin(kwin4_effect_kadunce
    SOURCES
        src/SpreadModel.cpp
        src/SpreadModel.h
        src/SpreadLayout.cpp
        src/SpreadLayout.h
        src/ProjectedCardGeometry.h
        src/BentoCompositeGeometry.h
        src/BentoProjectionSession.h
        src/CardLabelPresentation.h
        src/CardLabelRenderer.h
        src/GestureNote.h
        src/RegionProbe.h
        src/GestureNoteLabel.h
        src/StuckNotes.h
        src/StuckNotesWatcher.cpp
        src/StuckNotesWatcher.h
        src/SearchTyping.cpp
        src/SearchTyping.h
        src/NoteStackRenderer.h
        src/KeptPicture.h
        src/PictureProbe.h
        src/FrostedBox.h
        src/CardStageController.cpp
        src/CardTuning.h
        src/CardStageController.h
        src/CardStageInternal.h
        src/StageFocus.h
        src/BringHere.h
        src/NewWindowApps.h
        src/CardStagePoses.cpp
        src/CardStageKeyboard.cpp
        src/CardStageCarry.cpp
        src/CardStageBento.cpp
        src/CardStageRow.cpp
        src/ReleasePlace.h
        src/WindowPlace.h
        src/BentoLayout.cpp
        src/BentoLayout.h
        src/DesktopStageController.cpp
        src/DesktopZones.cpp
        src/DesktopStageController.h
        src/DesktopStageInternal.h
        src/DesktopStageArrivals.cpp
        src/DesktopStageLayouts.cpp
        src/DesktopStageDividers.cpp
        src/WorkspaceInputRouter.cpp
        src/WorkspaceInputRouter.h
        src/TouchEdge.h
        src/Effect.cpp
        src/Effect.h
        src/EffectInternal.h
        src/EffectDisplays.cpp
        src/EffectTable.cpp
        src/EffectNames.cpp
        src/WorkspaceNames.h
        src/EffectCarry.cpp
        src/EffectStacks.cpp
        src/EffectInput.cpp
        src/EffectEdgeSwipe.cpp
        src/EffectSentAway.cpp
        src/EffectStackKeys.cpp
        src/EffectTouchCarry.cpp
        src/EffectRoom.cpp
        src/EffectKeys.cpp
        src/EffectContext.cpp
        src/EffectNotes.cpp
        src/EffectOffers.cpp
        src/EffectOpenedFrom.cpp
        src/EffectLeaving.cpp
        src/EffectReveal.cpp
        src/EffectPaint.cpp
        src/EffectGuest.cpp
        src/EffectMemory.cpp
        src/EffectSignInGlass.cpp
        src/EffectSavedLayouts.cpp
        src/OpenedFrom.h
        src/OpenedFromWatch.h
        src/SavedLayout.h
        src/SessionEndHold.h
        src/SignInBurst.h
        src/WorkspaceMemory.h
        src/EffectShared.h
        src/DesktopRemoval.h
        src/PaintResult.h
        src/TableGesture.h
        src/TableLayout.h
        src/TableLayoutSource.cpp
        src/TableLayoutSource.h
        src/TablePresenter.cpp
        src/TablePresenter.h
        src/TableSavedLayouts.h
        src/SpokenLine.cpp
        src/SpokenLine.h
        src/SpreadReading.h
        src/SurfaceTone.h
        src/plugin.cpp
    INSTALL_NAMESPACE "kwin/effects/plugins/"
)

qt_add_resources(kwin4_effect_kadunce "kadunce_table"
    PREFIX "/kadunce"
    BASE src
    FILES src/table/Table.qml
        src/spoken/SpokenLine.qml
)

# The KWin this build plays on; Effect::supported() turns Cards off on another.
# The version the journal names it by.
target_compile_definitions(kwin4_effect_kadunce PRIVATE
    KADUNCE_BUILT_KWIN="${KWin_VERSION}"
    KADUNCE_REVISION="${PROJECT_VERSION}")

target_link_libraries(kwin4_effect_kadunce
    PRIVATE KDecoration3::KDecoration
    XCB::XCB
    Qt6::Core
    Qt6::DBus
    Qt6::Gui
    Qt6::GuiPrivate
    Qt6::Widgets
    Qt6::Quick
    KF6::GlobalAccel
    KF6::ConfigCore
    KF6::Service
    KF6::I18n
    KWin::kwin
)

include(CTest)
if(BUILD_TESTING)
    add_executable(kadunce-card-label-presentation-test
        tests/CardLabelPresentationTest.cpp)
    target_include_directories(kadunce-card-label-presentation-test PRIVATE src)
    target_link_libraries(kadunce-card-label-presentation-test PRIVATE Qt6::Core KF6::I18n)
    add_test(NAME card-label-presentation COMMAND kadunce-card-label-presentation-test)
    add_executable(kadunce-table-gesture-test tests/TableGestureTest.cpp)
    target_include_directories(kadunce-table-gesture-test PRIVATE src)
    target_link_libraries(kadunce-table-gesture-test PRIVATE Qt6::Core)
    add_test(NAME table-gesture COMMAND kadunce-table-gesture-test)
    # Table.qml loads with every piece shown: a QML mistake fails here, not at sign-in.
    add_executable(kadunce-table-qml-load-test tests/TableQmlLoadTest.cpp)
    target_compile_definitions(kadunce-table-qml-load-test PRIVATE
        KADUNCE_TABLE_QML="${CMAKE_CURRENT_SOURCE_DIR}/src/table/Table.qml")
    target_link_libraries(kadunce-table-qml-load-test PRIVATE Qt6::Gui Qt6::Quick)
    add_test(NAME table-qml-load COMMAND kadunce-table-qml-load-test)
    set_tests_properties(table-qml-load PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen SKIP_RETURN_CODE 77)
    add_executable(kadunce-table-layout-test tests/TableLayoutTest.cpp)
    target_include_directories(kadunce-table-layout-test PRIVATE src)
    target_link_libraries(kadunce-table-layout-test PRIVATE Qt6::Core)
    add_test(NAME table-layout COMMAND kadunce-table-layout-test)
    add_executable(kadunce-spread-reading-test tests/SpreadReadingTest.cpp)
    target_include_directories(kadunce-spread-reading-test PRIVATE src)
    target_link_libraries(kadunce-spread-reading-test PRIVATE Qt6::Core KF6::I18n)
    add_test(NAME spread-reading COMMAND kadunce-spread-reading-test)
    add_executable(kadunce-row-page-motion-test tests/RowPageMotionTest.cpp)
    target_include_directories(kadunce-row-page-motion-test PRIVATE src)
    target_link_libraries(kadunce-row-page-motion-test PRIVATE Qt6::Core)
    add_test(NAME row-page-motion COMMAND kadunce-row-page-motion-test)
    add_executable(kadunce-active-slide-test tests/ActiveSlideTest.cpp)
    target_include_directories(kadunce-active-slide-test PRIVATE src)
    add_test(NAME active-slide COMMAND kadunce-active-slide-test)
    add_executable(kadunce-held-pointer-test tests/HeldPointerTest.cpp)
    target_include_directories(kadunce-held-pointer-test PRIVATE src)
    target_link_libraries(kadunce-held-pointer-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-held-pointer-test PRIVATE -UNDEBUG)
    add_test(NAME held-pointer COMMAND kadunce-held-pointer-test)
    add_executable(kadunce-held-card-draw-test tests/HeldCardDrawTest.cpp)
    target_include_directories(kadunce-held-card-draw-test PRIVATE src)
    target_compile_options(kadunce-held-card-draw-test PRIVATE -UNDEBUG)
    add_test(NAME held-card-draw COMMAND kadunce-held-card-draw-test)
    add_executable(kadunce-bento-crossings-test tests/BentoCrossingsTest.cpp)
    target_include_directories(kadunce-bento-crossings-test PRIVATE src)
    target_compile_options(kadunce-bento-crossings-test PRIVATE -UNDEBUG)
    add_test(NAME bento-crossings COMMAND kadunce-bento-crossings-test)
    add_executable(kadunce-sizes-itself-test tests/SizesItselfTest.cpp)
    target_include_directories(kadunce-sizes-itself-test PRIVATE src)
    target_link_libraries(kadunce-sizes-itself-test PRIVATE Qt6::Core)
    add_test(NAME sizes-itself COMMAND kadunce-sizes-itself-test)
    add_executable(kadunce-own-size-test tests/OwnSizeTest.cpp)
    target_include_directories(kadunce-own-size-test PRIVATE src)
    target_compile_options(kadunce-own-size-test PRIVATE -UNDEBUG)
    add_test(NAME own-size COMMAND kadunce-own-size-test)
    add_executable(kadunce-active-step-test tests/ActiveStepTest.cpp)
    target_include_directories(kadunce-active-step-test PRIVATE src)
    target_compile_options(kadunce-active-step-test PRIVATE -UNDEBUG)
    add_test(NAME active-step COMMAND kadunce-active-step-test)
    add_executable(kadunce-row-travel-test tests/RowTravelTest.cpp)
    target_include_directories(kadunce-row-travel-test PRIVATE src)
    target_compile_options(kadunce-row-travel-test PRIVATE -UNDEBUG)
    add_test(NAME row-travel COMMAND kadunce-row-travel-test)
    add_executable(kadunce-pane-arrival-test tests/PaneArrivalTest.cpp)
    target_include_directories(kadunce-pane-arrival-test PRIVATE src)
    target_compile_options(kadunce-pane-arrival-test PRIVATE -UNDEBUG)
    add_test(NAME pane-arrival COMMAND kadunce-pane-arrival-test)
    add_executable(kadunce-pane-places-test tests/PanePlacesTest.cpp src/BentoLayout.cpp)
    target_include_directories(kadunce-pane-places-test PRIVATE src)
    target_link_libraries(kadunce-pane-places-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-pane-places-test PRIVATE -UNDEBUG)
    add_test(NAME pane-places COMMAND kadunce-pane-places-test)
    add_executable(kadunce-pane-resize-picture-test tests/PaneResizePictureTest.cpp)
    target_include_directories(kadunce-pane-resize-picture-test PRIVATE src)
    target_compile_options(kadunce-pane-resize-picture-test PRIVATE -UNDEBUG)
    add_test(NAME pane-resize-picture COMMAND kadunce-pane-resize-picture-test)
    add_executable(kadunce-pane-leaving-test tests/PaneLeavingTest.cpp)
    target_include_directories(kadunce-pane-leaving-test PRIVATE src)
    target_link_libraries(kadunce-pane-leaving-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-pane-leaving-test PRIVATE -UNDEBUG)
    add_test(NAME pane-leaving COMMAND kadunce-pane-leaving-test)
    add_executable(kadunce-pane-reveal-test tests/PaneRevealTest.cpp)
    target_include_directories(kadunce-pane-reveal-test PRIVATE src)
    target_compile_options(kadunce-pane-reveal-test PRIVATE -UNDEBUG)
    add_test(NAME pane-reveal COMMAND kadunce-pane-reveal-test)
    add_executable(kadunce-carry-row-test tests/CarryRowTest.cpp)
    target_include_directories(kadunce-carry-row-test PRIVATE src)
    target_compile_options(kadunce-carry-row-test PRIVATE -UNDEBUG)
    add_test(NAME carry-row COMMAND kadunce-carry-row-test)
    add_executable(kadunce-keys-test tests/KadunceKeysTest.cpp)
    target_include_directories(kadunce-keys-test PRIVATE src)
    target_link_libraries(kadunce-keys-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-keys-test PRIVATE -UNDEBUG)
    add_test(NAME kadunce-keys COMMAND kadunce-keys-test)
    add_executable(kadunce-key-focus-test tests/KeyFocusTest.cpp)
    target_include_directories(kadunce-key-focus-test PRIVATE src)
    target_link_libraries(kadunce-key-focus-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-key-focus-test PRIVATE -UNDEBUG)
    add_test(NAME key-focus COMMAND kadunce-key-focus-test)
    add_executable(kadunce-stack-browse-motion-test tests/StackBrowseMotionTest.cpp)
    target_include_directories(kadunce-stack-browse-motion-test PRIVATE src)
    add_test(NAME stack-browse-motion COMMAND kadunce-stack-browse-motion-test)
    add_executable(kadunce-stack-step-motion-test tests/StackStepMotionTest.cpp)
    target_include_directories(kadunce-stack-step-motion-test PRIVATE src)
    add_test(NAME stack-step-motion COMMAND kadunce-stack-step-motion-test)
    add_executable(kadunce-motion-time-test tests/MotionTimeTest.cpp)
    target_include_directories(kadunce-motion-time-test PRIVATE src)
    add_test(NAME motion-time COMMAND kadunce-motion-time-test)
    add_executable(kadunce-carry-paint-test tests/CarryPaintPlanTest.cpp)
    target_include_directories(kadunce-carry-paint-test PRIVATE src)
    target_link_libraries(kadunce-carry-paint-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-carry-paint-test PRIVATE -UNDEBUG)
    add_test(NAME carry-paint COMMAND kadunce-carry-paint-test)
    add_executable(kadunce-carry-input-route-test tests/CarryInputRouteTest.cpp)
    target_include_directories(kadunce-carry-input-route-test PRIVATE src)
    target_link_libraries(kadunce-carry-input-route-test PRIVATE Qt6::Core)
    add_test(NAME carry-input-route COMMAND kadunce-carry-input-route-test)
    add_executable(kadunce-carry-contacts-test tests/CarryContactsTest.cpp)
    target_include_directories(kadunce-carry-contacts-test PRIVATE src)
    target_link_libraries(kadunce-carry-contacts-test PRIVATE Qt6::Core)
    add_test(NAME carry-contacts COMMAND kadunce-carry-contacts-test)
    add_executable(kadunce-bento-transfer-test tests/BentoSessionTransferTest.cpp src/BentoLayout.cpp)
    target_include_directories(kadunce-bento-transfer-test PRIVATE src)
    target_link_libraries(kadunce-bento-transfer-test PRIVATE Qt6::Core)
    add_test(NAME bento-transfer COMMAND kadunce-bento-transfer-test)
    add_executable(kadunce-carry-session-test tests/CarrySessionTest.cpp)
    target_include_directories(kadunce-carry-session-test PRIVATE src)
    target_link_libraries(kadunce-carry-session-test PRIVATE Qt6::Core)
    add_test(NAME carry-session COMMAND kadunce-carry-session-test)
    add_executable(kadunce-workspace-state-test
        tests/WorkspaceStateTest.cpp src/SpreadModel.cpp)
    target_include_directories(kadunce-workspace-state-test PRIVATE src)
    target_link_libraries(kadunce-workspace-state-test PRIVATE Qt6::Core)
    add_test(NAME workspace-state COMMAND kadunce-workspace-state-test)
    add_executable(kadunce-deliberate-edge-entry-test tests/DeliberateEdgeEntryTest.cpp)
    target_include_directories(kadunce-deliberate-edge-entry-test PRIVATE src)
    target_link_libraries(kadunce-deliberate-edge-entry-test PRIVATE Qt6::Core)
    add_test(NAME deliberate-edge-entry COMMAND kadunce-deliberate-edge-entry-test)
    add_executable(kadunce-lone-card-place-test tests/LoneCardPlaceTest.cpp)
    target_include_directories(kadunce-lone-card-place-test PRIVATE src)
    target_link_libraries(kadunce-lone-card-place-test PRIVATE Qt6::Core)
    add_test(NAME lone-card-place COMMAND kadunce-lone-card-place-test)
    add_executable(kadunce-gesture-note-test tests/GestureNoteTest.cpp)
    target_include_directories(kadunce-gesture-note-test PRIVATE src)
    target_link_libraries(kadunce-gesture-note-test PRIVATE Qt6::Core KF6::I18n)
    add_test(NAME gesture-note COMMAND kadunce-gesture-note-test)
    add_executable(kadunce-surface-tone-test tests/SurfaceToneTest.cpp)
    target_include_directories(kadunce-surface-tone-test PRIVATE src)
    target_link_libraries(kadunce-surface-tone-test PRIVATE Qt6::Gui KF6::ConfigCore)
    add_test(NAME surface-tone COMMAND kadunce-surface-tone-test)
    add_executable(kadunce-stuck-notes-test tests/StuckNotesTest.cpp)
    target_include_directories(kadunce-stuck-notes-test PRIVATE src)
    target_link_libraries(kadunce-stuck-notes-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-stuck-notes-test PRIVATE -UNDEBUG)
    add_test(NAME stuck-notes COMMAND kadunce-stuck-notes-test)
    add_executable(kadunce-note-placement-test tests/NotePlacementTest.cpp)
    target_include_directories(kadunce-note-placement-test PRIVATE src)
    target_link_libraries(kadunce-note-placement-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-note-placement-test PRIVATE -UNDEBUG)
    add_test(NAME note-placement COMMAND kadunce-note-placement-test)
    add_executable(kadunce-zone-contract-test tests/ZoneContractTest.cpp)
    target_include_directories(kadunce-zone-contract-test PRIVATE src)
    target_link_libraries(kadunce-zone-contract-test PRIVATE Qt6::Core)
    target_compile_options(kadunce-zone-contract-test PRIVATE -UNDEBUG)
    add_test(NAME zone-contract COMMAND kadunce-zone-contract-test)
    add_executable(kadunce-touch-display-test tests/TouchDisplayTest.cpp)
    target_include_directories(kadunce-touch-display-test PRIVATE src)
    target_link_libraries(kadunce-touch-display-test PRIVATE Qt6::Core)
    add_test(NAME touch-display COMMAND kadunce-touch-display-test)
    add_executable(kadunce-touch-edge-test tests/TouchEdgeTest.cpp)
    target_include_directories(kadunce-touch-edge-test PRIVATE src)
    target_link_libraries(kadunce-touch-edge-test PRIVATE Qt6::Core)
    add_test(NAME touch-edge COMMAND kadunce-touch-edge-test)
    add_executable(kadunce-session-end-hold-test tests/SessionEndHoldTest.cpp)
    target_include_directories(kadunce-session-end-hold-test PRIVATE src)
    target_link_libraries(kadunce-session-end-hold-test PRIVATE Qt6::Core)
    add_test(NAME session-end-hold COMMAND kadunce-session-end-hold-test)
    add_executable(kadunce-workspace-names-test tests/WorkspaceNamesTest.cpp)
    target_include_directories(kadunce-workspace-names-test PRIVATE src)
    target_link_libraries(kadunce-workspace-names-test PRIVATE Qt6::Core)
    add_test(NAME workspace-names COMMAND kadunce-workspace-names-test)
    add_executable(kadunce-workspace-memory-test tests/WorkspaceMemoryTest.cpp)
    target_include_directories(kadunce-workspace-memory-test PRIVATE src)
    target_link_libraries(kadunce-workspace-memory-test PRIVATE Qt6::Core)
    add_test(NAME workspace-memory COMMAND kadunce-workspace-memory-test)
    add_executable(kadunce-saved-layout-test tests/SavedLayoutTest.cpp)
    target_include_directories(kadunce-saved-layout-test PRIVATE src)
    target_link_libraries(kadunce-saved-layout-test PRIVATE Qt6::Core)
    add_test(NAME saved-layout COMMAND kadunce-saved-layout-test)
    add_executable(kadunce-typed-keyboards-test tests/TypedKeyboardsTest.cpp)
    target_include_directories(kadunce-typed-keyboards-test PRIVATE src)
    target_link_libraries(kadunce-typed-keyboards-test PRIVATE Qt6::Core)
    add_test(NAME typed-keyboards COMMAND kadunce-typed-keyboards-test)
    add_executable(kadunce-sign-in-burst-test tests/SignInBurstTest.cpp)
    target_include_directories(kadunce-sign-in-burst-test PRIVATE src)
    target_link_libraries(kadunce-sign-in-burst-test PRIVATE Qt6::Core)
    add_test(NAME sign-in-burst COMMAND kadunce-sign-in-burst-test)
    add_executable(kadunce-opened-from-test tests/OpenedFromTest.cpp)
    target_include_directories(kadunce-opened-from-test PRIVATE src)
    target_link_libraries(kadunce-opened-from-test PRIVATE Qt6::Core)
    add_test(NAME opened-from COMMAND kadunce-opened-from-test)
    add_executable(kadunce-desktop-removal-test tests/DesktopRemovalTest.cpp)
    target_include_directories(kadunce-desktop-removal-test PRIVATE src)
    target_link_libraries(kadunce-desktop-removal-test PRIVATE Qt6::Core)
    add_test(NAME desktop-removal COMMAND kadunce-desktop-removal-test)
    add_executable(kadunce-release-place-test tests/ReleasePlaceTest.cpp)
    target_include_directories(kadunce-release-place-test PRIVATE src)
    target_link_libraries(kadunce-release-place-test PRIVATE Qt6::Core)
    add_test(NAME release-place COMMAND kadunce-release-place-test)
    add_executable(kadunce-display-sizing-test tests/DisplaySizingTest.cpp)
    target_include_directories(kadunce-display-sizing-test PRIVATE src)
    target_link_libraries(kadunce-display-sizing-test PRIVATE Qt6::Core)
    add_test(NAME display-sizing COMMAND kadunce-display-sizing-test)
    add_executable(kadunce-log-name-test tests/LogNameTest.cpp)
    target_include_directories(kadunce-log-name-test PRIVATE src)
    target_link_libraries(kadunce-log-name-test PRIVATE Qt6::Core)
    add_test(NAME log-name COMMAND kadunce-log-name-test)
    add_executable(kadunce-guest-caller-test tests/GuestCallerTest.cpp)
    target_include_directories(kadunce-guest-caller-test PRIVATE src)
    target_link_libraries(kadunce-guest-caller-test PRIVATE Qt6::Core)
    add_test(NAME guest-caller COMMAND kadunce-guest-caller-test)
    add_executable(kadunce-caller-trust-test tests/CallerTrustTest.cpp)
    target_include_directories(kadunce-caller-trust-test PRIVATE src)
    target_link_libraries(kadunce-caller-trust-test PRIVATE Qt6::Core)
    add_test(NAME caller-trust COMMAND kadunce-caller-trust-test)
    add_executable(kadunce-kwin-match-test tests/KWinMatchTest.cpp)
    target_include_directories(kadunce-kwin-match-test PRIVATE src)
    target_link_libraries(kadunce-kwin-match-test PRIVATE Qt6::Core)
    add_test(NAME kwin-match COMMAND kadunce-kwin-match-test)
    add_executable(kadunce-room-offer-test tests/RoomOfferTest.cpp)
    target_include_directories(kadunce-room-offer-test PRIVATE src)
    target_link_libraries(kadunce-room-offer-test PRIVATE Qt6::Core)
    add_test(NAME room-offer COMMAND kadunce-room-offer-test)
    add_executable(kadunce-stack-scrub-test tests/StackScrubTest.cpp)
    target_include_directories(kadunce-stack-scrub-test PRIVATE src)
    add_test(NAME stack-scrub COMMAND kadunce-stack-scrub-test)
    add_executable(kadunce-pane-stack-aim-test tests/PaneStackAimTest.cpp)
    target_include_directories(kadunce-pane-stack-aim-test PRIVATE src)
    target_link_libraries(kadunce-pane-stack-aim-test PRIVATE Qt6::Core)
    add_test(NAME pane-stack-aim COMMAND kadunce-pane-stack-aim-test)
    add_executable(kadunce-card-ownership-test tests/CardOwnershipTest.cpp)
    target_include_directories(kadunce-card-ownership-test PRIVATE src)
    target_link_libraries(kadunce-card-ownership-test PRIVATE Qt6::Core)
    add_test(NAME card-ownership COMMAND kadunce-card-ownership-test)
    add_executable(kadunce-card-book-test tests/CardBookTest.cpp)
    target_include_directories(kadunce-card-book-test PRIVATE src)
    target_link_libraries(kadunce-card-book-test PRIVATE Qt6::Core)
    add_test(NAME card-book COMMAND kadunce-card-book-test)
    add_executable(kadunce-ownership-handoff-test
        tests/OwnershipHandoffTest.cpp src/SpreadModel.cpp)
    target_include_directories(kadunce-ownership-handoff-test PRIVATE src)
    target_link_libraries(kadunce-ownership-handoff-test PRIVATE Qt6::Core)
    add_test(NAME ownership-handoff COMMAND kadunce-ownership-handoff-test)
    add_executable(kadunce-workspace-snapshot-test
        tests/WorkspaceSnapshotTest.cpp src/SpreadModel.cpp)
    target_include_directories(kadunce-workspace-snapshot-test PRIVATE src)
    target_link_libraries(kadunce-workspace-snapshot-test PRIVATE Qt6::Core)
    add_test(NAME workspace-snapshot COMMAND kadunce-workspace-snapshot-test)
    add_executable(kadunce-panel-input-test tests/PanelInputTest.cpp
        src/WorkspaceInputRouter.cpp src/SpreadLayout.cpp src/SpreadModel.cpp)
    target_include_directories(kadunce-panel-input-test PRIVATE src)
    target_link_libraries(kadunce-panel-input-test PRIVATE KWin::kwin Qt6::Core)
    add_test(NAME panel-input COMMAND kadunce-panel-input-test)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    find_program(DBUS_RUN_SESSION dbus-run-session REQUIRED)
    add_executable(kadunce-window-handling-test tests/WindowHandlingTest.cpp src/BentoLayout.cpp src/SpreadLayout.cpp)
    target_include_directories(kadunce-window-handling-test PRIVATE src)
    target_compile_definitions(kadunce-window-handling-test PRIVATE
        KADUNCE_SETTINGS_KEYS="${CMAKE_CURRENT_SOURCE_DIR}/settings-keys")
    target_link_libraries(kadunce-window-handling-test PRIVATE KWin::kwin KF6::ConfigCore Qt6::Test)
    add_test(NAME window-handling COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:kadunce-window-handling-test>)
    add_executable(kadunce-placement-aim-test tests/PlacementAimTest.cpp)
    target_include_directories(kadunce-placement-aim-test PRIVATE src)
    target_link_libraries(kadunce-placement-aim-test PRIVATE Qt6::Core)
    add_test(NAME placement-aim COMMAND kadunce-placement-aim-test)
    add_executable(kadunce-pending-launch-test tests/PendingLaunchTest.cpp)
    target_include_directories(kadunce-pending-launch-test PRIVATE src)
    target_link_libraries(kadunce-pending-launch-test PRIVATE Qt6::Core)
    add_test(NAME pending-launch COMMAND kadunce-pending-launch-test)
    add_executable(kadunce-launch-identity-test tests/LaunchIdentityTest.cpp)
    target_include_directories(kadunce-launch-identity-test PRIVATE src)
    target_link_libraries(kadunce-launch-identity-test PRIVATE Qt6::Core)
    add_test(NAME launch-identity COMMAND kadunce-launch-identity-test)
    add_executable(kadunce-spread-model-test
        tests/SpreadModelTest.cpp
        src/SpreadModel.cpp
    )
    target_include_directories(kadunce-spread-model-test PRIVATE src)
    add_test(NAME spread-model COMMAND kadunce-spread-model-test)

    add_executable(kadunce-spread-layout-test
        tests/SpreadLayoutTest.cpp
        src/SpreadLayout.cpp
    )
    target_include_directories(kadunce-spread-layout-test PRIVATE src)
    add_test(NAME spread-layout COMMAND kadunce-spread-layout-test)

    add_executable(kadunce-projected-card-geometry-test
        tests/ProjectedCardGeometryTest.cpp
        src/SpreadLayout.cpp
    )
    target_include_directories(kadunce-projected-card-geometry-test PRIVATE src)
    add_test(NAME projected-card-geometry COMMAND kadunce-projected-card-geometry-test)

    add_executable(kadunce-bento-composite-geometry-test
        tests/BentoCompositeGeometryTest.cpp
        src/BentoLayout.cpp
        src/SpreadLayout.cpp
    )
    target_include_directories(kadunce-bento-composite-geometry-test PRIVATE src)
    add_test(NAME bento-composite-geometry COMMAND kadunce-bento-composite-geometry-test)

    add_executable(kadunce-bento-projection-session-test
        tests/BentoProjectionSessionTest.cpp
    )
    target_include_directories(kadunce-bento-projection-session-test PRIVATE src)
    target_link_libraries(kadunce-bento-projection-session-test PRIVATE KWin::kwin Qt6::Core)
    add_test(NAME bento-projection-session COMMAND kadunce-bento-projection-session-test)

    add_executable(kadunce-bento-layout-test
        tests/BentoLayoutTest.cpp
        src/BentoLayout.cpp
    )
    target_include_directories(kadunce-bento-layout-test PRIVATE src)
    target_link_libraries(kadunce-bento-layout-test PRIVATE Qt6::Core)
    add_test(NAME bento-layout COMMAND kadunce-bento-layout-test)
endif()
