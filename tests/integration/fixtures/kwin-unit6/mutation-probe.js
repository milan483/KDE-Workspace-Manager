var results = {
    phase: "mutation",
    version: "KWin 6.8.3",
    geometrySetter: "Window.frameGeometry assignment"
};
var timer = new QTimer(workspace);
timer.interval = 300;
var stage = 0;
var windowWaits = 0;
var mainWindow = null;
var fixedWindow = null;
var ruleLockedWindow = null;
var originalDesktop = null;
var alphaDesktop = null;
var betaDesktop = null;

function findDesktopByName(name) {
    var desktops = workspace.desktops;
    for (var i = 0; i < desktops.length; ++i) {
        if (String(desktops[i].name) === name) {
            return desktops[i];
        }
    }
    return null;
}

function desktopRecords() {
    return workspace.desktops.map(function(desktop) {
        return {id: String(desktop.id), name: String(desktop.name)};
    });
}

function rectangle(window) {
    return {
        x: Number(window.frameGeometry.x),
        y: Number(window.frameGeometry.y),
        width: Number(window.frameGeometry.width),
        height: Number(window.frameGeometry.height)
    };
}

function desktopIds(window) {
    return window.desktops.map(function(desktop) { return String(desktop.id); });
}

function finish(error) {
    timer.stop();
    if (error) {
        results.error = String(error);
        results.phase = "failed";
    } else {
        results.phase = "complete";
    }
    callDBus("org.kde.KWMUnit6Probe", "/Probe", "org.kde.KWMUnit6Probe", "record",
             JSON.stringify(results));
}

timer.timeout.connect(function() {
    try {
        if (stage === 0) {
            var windows = workspace.windowList();
            for (var i = 0; i < windows.length; ++i) {
                var caption = String(windows[i].caption);
                if (caption.indexOf("KWM Unit 6 Feasibility Fixture Main") >= 0) {
                    mainWindow = windows[i];
                } else if (caption.indexOf("KWM Unit 6 Feasibility Fixture Fixed") >= 0) {
                    fixedWindow = windows[i];
                } else if (caption.indexOf("KWM Unit 6 Feasibility Fixture Rule-Locked") >= 0) {
                    ruleLockedWindow = windows[i];
                }
            }
            if (!mainWindow || !fixedWindow || !ruleLockedWindow) {
                if (++windowWaits > 30) {
                    finish("Timed out waiting for all three disposable fixture windows.");
                }
                return;
            }
            originalDesktop = workspace.currentDesktop;
            var workArea = workspace.clientArea(KWin.MaximizeArea, mainWindow);
            results.environment = {
                screens: workspace.screens.length,
                initialDesktops: desktopRecords(),
                originalActiveDesktopId: String(originalDesktop.id),
                workArea: {
                    x: Number(workArea.x), y: Number(workArea.y),
                    width: Number(workArea.width), height: Number(workArea.height)
                },
                mainWindow: {
                    id: String(mainWindow.internalId),
                    desktopFileName: String(mainWindow.desktopFileName),
                    resourceClass: String(mainWindow.resourceClass),
                    frameGeometry: rectangle(mainWindow),
                    moveable: Boolean(mainWindow.moveable),
                    resizeable: Boolean(mainWindow.resizeable),
                    maximizable: Boolean(mainWindow.maximizable),
                    fullScreenable: Boolean(mainWindow.fullScreenable),
                    maximizeMode: Number(mainWindow.maximizeMode)
                },
                fixedWindow: {
                    id: String(fixedWindow.internalId),
                    frameGeometry: rectangle(fixedWindow),
                    moveable: Boolean(fixedWindow.moveable),
                    resizeable: Boolean(fixedWindow.resizeable),
                    maximizable: Boolean(fixedWindow.maximizable),
                    fullScreenable: Boolean(fixedWindow.fullScreenable)
                },
                ruleLockedWindow: {
                    id: String(ruleLockedWindow.internalId),
                    caption: String(ruleLockedWindow.caption),
                    desktopFileName: String(ruleLockedWindow.desktopFileName),
                    resourceClass: String(ruleLockedWindow.resourceClass),
                    frameGeometry: rectangle(ruleLockedWindow),
                    specialWindow: Boolean(ruleLockedWindow.specialWindow),
                    popupWindow: Boolean(ruleLockedWindow.popupWindow),
                    transient: Boolean(ruleLockedWindow.transient),
                    fullScreen: Boolean(ruleLockedWindow.fullScreen),
                    moveable: Boolean(ruleLockedWindow.moveable),
                    moveableAcrossScreens: Boolean(ruleLockedWindow.moveableAcrossScreens),
                    resizeable: Boolean(ruleLockedWindow.resizeable),
                    maximizable: Boolean(ruleLockedWindow.maximizable),
                    fullScreenable: Boolean(ruleLockedWindow.fullScreenable)
                }
            };
            workspace.createDesktop(1, "KWM Unit 6 Alpha");
            stage = 1;
            return;
        }

        if (stage === 1) {
            alphaDesktop = findDesktopByName("KWM Unit 6 Alpha");
            if (!alphaDesktop) {
                throw "KWin did not create the desktop at requested position 1.";
            }
            results.desktopCreationAlpha = {
                id: String(alphaDesktop.id),
                order: desktopRecords()
            };
            workspace.createDesktop(1, "KWM Unit 6 Beta");
            stage = 2;
            return;
        }

        if (stage === 2) {
            betaDesktop = findDesktopByName("KWM Unit 6 Beta");
            if (!betaDesktop) {
                throw "KWin did not create the second desktop at requested position 1.";
            }
            var betaIdBeforeRename = String(betaDesktop.id);
            betaDesktop.name = "KWM Unit 6 Beta Renamed";
            results.desktopCreationAndRename = {
                alphaId: String(alphaDesktop.id),
                betaId: betaIdBeforeRename,
                betaNameAfterRename: String(betaDesktop.name),
                orderedDesktops: desktopRecords()
            };
            stage = 3;
            return;
        }

        if (stage === 3) {
            mainWindow.desktops = [alphaDesktop];
            results.membershipSingle = {
                requested: [String(alphaDesktop.id)],
                actual: desktopIds(mainWindow),
                allDesktops: Boolean(mainWindow.onAllDesktops)
            };

            mainWindow.desktops = [alphaDesktop, betaDesktop];
            results.membershipMultiple = {
                requested: [String(alphaDesktop.id), String(betaDesktop.id)],
                actual: desktopIds(mainWindow),
                allDesktops: Boolean(mainWindow.onAllDesktops)
            };

            mainWindow.onAllDesktops = true;
            results.membershipAll = {
                onAllDesktops: Boolean(mainWindow.onAllDesktops),
                actualDesktopIds: desktopIds(mainWindow)
            };

            mainWindow.onAllDesktops = false;
            mainWindow.desktops = [originalDesktop];
            results.membershipRestored = {
                onAllDesktops: Boolean(mainWindow.onAllDesktops),
                actual: desktopIds(mainWindow)
            };
            stage = 4;
            return;
        }

        if (stage === 4) {
            mainWindow.desktops = [betaDesktop];
            workspace.currentDesktop = originalDesktop;
            var inactiveBefore = rectangle(mainWindow);
            var inactiveTarget = Object.assign({}, mainWindow.frameGeometry);
            inactiveTarget.x = 150;
            inactiveTarget.y = 160;
            inactiveTarget.width = 500;
            inactiveTarget.height = 350;
            mainWindow.frameGeometry = inactiveTarget;
            results.geometryOnInactiveDesktop = {
                target: {x: 150, y: 160, width: 500, height: 350},
                before: inactiveBefore,
                immediateReadback: rectangle(mainWindow),
                activeDesktopId: String(workspace.currentDesktop.id)
            };
            stage = 5;
            return;
        }

        if (stage === 5) {
            results.geometryOnInactiveDesktop.delayedReadback = rectangle(mainWindow);
            workspace.currentDesktop = betaDesktop;
            stage = 50;
            return;
        }

        if (stage === 50) {
            var activeBefore = rectangle(mainWindow);
            var activeTarget = Object.assign({}, mainWindow.frameGeometry);
            activeTarget.x = 180;
            activeTarget.y = 190;
            activeTarget.width = 520;
            activeTarget.height = 360;
            mainWindow.frameGeometry = activeTarget;
            results.geometryOnActiveDesktop = {
                target: {x: 180, y: 190, width: 520, height: 360},
                before: activeBefore,
                immediateReadback: rectangle(mainWindow),
                activeDesktopId: String(workspace.currentDesktop.id)
            };
            stage = 6;
            return;
        }

        if (stage === 6) {
            results.geometryOnActiveDesktop.delayedReadback = rectangle(mainWindow);
            workspace.currentDesktop = originalDesktop;
            mainWindow.desktops = [originalDesktop];
            workspace.activeWindow = mainWindow;
            results.activeDesktopRestoration = {
                expected: String(originalDesktop.id),
                actual: String(workspace.currentDesktop.id),
                mainWindowActive: Boolean(mainWindow.active)
            };
            var fractionalTarget = Object.assign({}, mainWindow.frameGeometry);
            fractionalTarget.x = 180.25;
            fractionalTarget.y = 190.5;
            fractionalTarget.width = 520.75;
            fractionalTarget.height = 360.5;
            mainWindow.frameGeometry = fractionalTarget;
            results.fractionalGeometry = {
                requested: {x: 180.25, y: 190.5, width: 520.75, height: 360.5},
                immediateReadback: rectangle(mainWindow)
            };
            stage = 7;
            return;
        }

        if (stage === 7) {
            results.fractionalGeometry.delayedReadback = rectangle(mainWindow);
            var outOfBoundsTarget = Object.assign({}, mainWindow.frameGeometry);
            outOfBoundsTarget.x = -200;
            outOfBoundsTarget.y = -150;
            outOfBoundsTarget.width = 1800;
            outOfBoundsTarget.height = 1200;
            mainWindow.frameGeometry = outOfBoundsTarget;
            results.outOfBoundsGeometry = {
                requested: {x: -200, y: -150, width: 1800, height: 1200},
                immediateReadback: rectangle(mainWindow)
            };
            stage = 8;
            return;
        }

        if (stage === 8) {
            results.outOfBoundsGeometry.delayedReadback = rectangle(mainWindow);
            var originalFrame = results.environment.mainWindow.frameGeometry;
            var restoreTarget = Object.assign({}, mainWindow.frameGeometry);
            restoreTarget.x = originalFrame.x;
            restoreTarget.y = originalFrame.y;
            restoreTarget.width = originalFrame.width;
            restoreTarget.height = originalFrame.height;
            mainWindow.frameGeometry = restoreTarget;
            stage = 9;
            return;
        }

        if (stage === 9) {
            results.geometryRestored = rectangle(mainWindow);
            mainWindow.setMaximize(false, false);
            stage = 10;
            return;
        }

        if (stage === 10) {
            results.maximizeNone = Number(mainWindow.maximizeMode);
            mainWindow.setMaximize(true, false);
            stage = 11;
            return;
        }

        if (stage === 11) {
            results.maximizeVertical = Number(mainWindow.maximizeMode);
            results.maximizeVerticalCapabilities = {
                moveable: Boolean(mainWindow.moveable),
                resizeable: Boolean(mainWindow.resizeable),
                maximizable: Boolean(mainWindow.maximizable),
                fullScreenable: Boolean(mainWindow.fullScreenable)
            };
            mainWindow.setMaximize(false, true);
            stage = 12;
            return;
        }

        if (stage === 12) {
            results.maximizeHorizontal = Number(mainWindow.maximizeMode);
            results.maximizeHorizontalCapabilities = {
                moveable: Boolean(mainWindow.moveable),
                resizeable: Boolean(mainWindow.resizeable),
                maximizable: Boolean(mainWindow.maximizable),
                fullScreenable: Boolean(mainWindow.fullScreenable)
            };
            mainWindow.setMaximize(true, true);
            stage = 13;
            return;
        }

        if (stage === 13) {
            results.maximizeFull = Number(mainWindow.maximizeMode);
            results.maximizeFullCapabilities = {
                moveable: Boolean(mainWindow.moveable),
                resizeable: Boolean(mainWindow.resizeable),
                maximizable: Boolean(mainWindow.maximizable),
                fullScreenable: Boolean(mainWindow.fullScreenable)
            };
            mainWindow.setMaximize(false, false);
            mainWindow.fullScreen = true;
            var fullscreenTarget = Object.assign({}, mainWindow.frameGeometry);
            fullscreenTarget.x = 300;
            fullscreenTarget.y = 200;
            fullscreenTarget.width = 600;
            fullscreenTarget.height = 350;
            mainWindow.frameGeometry = fullscreenTarget;
            results.geometryDuringFullscreen = {
                requested: {x: 300, y: 200, width: 600, height: 350},
                immediateReadback: rectangle(mainWindow)
            };
            stage = 14;
            return;
        }

        if (stage === 14) {
            results.fullscreenEnabled = {
                actual: Boolean(mainWindow.fullScreen),
                frameGeometry: rectangle(mainWindow),
                capabilities: {
                    moveable: Boolean(mainWindow.moveable),
                    resizeable: Boolean(mainWindow.resizeable),
                    maximizable: Boolean(mainWindow.maximizable),
                    fullScreenable: Boolean(mainWindow.fullScreenable)
                }
            };
            mainWindow.fullScreen = false;
            stage = 15;
            return;
        }

        if (stage === 15) {
            results.fullscreenDisabled = {
                actual: Boolean(mainWindow.fullScreen),
                frameGeometryAfterExit: rectangle(mainWindow),
                capabilitiesAfterExit: {
                    moveable: Boolean(mainWindow.moveable),
                    resizeable: Boolean(mainWindow.resizeable),
                    maximizable: Boolean(mainWindow.maximizable),
                    fullScreenable: Boolean(mainWindow.fullScreenable)
                }
            };
            mainWindow.minimized = true;
            stage = 16;
            return;
        }

        if (stage === 16) {
            results.minimizedEnabled = {
                minimized: Boolean(mainWindow.minimized),
                capabilities: {
                    moveable: Boolean(mainWindow.moveable),
                    resizeable: Boolean(mainWindow.resizeable),
                    maximizable: Boolean(mainWindow.maximizable),
                    fullScreenable: Boolean(mainWindow.fullScreenable)
                }
            };
            mainWindow.minimized = false;
            mainWindow.setMaximize(true, false);
            stage = 17;
            return;
        }

        if (stage === 17) {
            results.maximizeBeforeMinimize = Number(mainWindow.maximizeMode);
            mainWindow.minimized = true;
            stage = 18;
            return;
        }

        if (stage === 18) {
            results.minimizedWhileVerticallyMaximized = {
                minimized: Boolean(mainWindow.minimized),
                maximizeMode: Number(mainWindow.maximizeMode)
            };
            mainWindow.minimized = false;
            stage = 19;
            return;
        }

        if (stage === 19) {
            results.unminimizedRetainedMaximize = {
                minimized: Boolean(mainWindow.minimized),
                maximizeMode: Number(mainWindow.maximizeMode)
            };
            mainWindow.setMaximize(false, false);
            workspace.activeWindow = fixedWindow;
            var fixedBefore = rectangle(fixedWindow);
            var fixedTarget = Object.assign({}, fixedWindow.frameGeometry);
            fixedTarget.width = fixedBefore.width + 80;
            fixedTarget.height = fixedBefore.height + 60;
            fixedWindow.frameGeometry = fixedTarget;
            results.fixedSizeGeometryAttempt = {
                capabilities: {
                    moveable: Boolean(fixedWindow.moveable),
                    resizeable: Boolean(fixedWindow.resizeable),
                    maximizable: Boolean(fixedWindow.maximizable)
                },
                before: fixedBefore,
                requested: {width: fixedTarget.width, height: fixedTarget.height},
                immediateReadback: rectangle(fixedWindow)
            };
            stage = 20;
            return;
        }

        if (stage === 20) {
            results.fixedSizeGeometryAttempt.delayedReadback = rectangle(fixedWindow);
            workspace.activeWindow = mainWindow;
            mainWindow.fullScreen = false;
            mainWindow.minimized = false;
            mainWindow.setMaximize(false, false);
            mainWindow.desktops = [originalDesktop];
            fixedWindow.desktops = [originalDesktop];
            workspace.currentDesktop = originalDesktop;

            var originalFrame = results.environment.mainWindow.frameGeometry;
            var restoreTarget = Object.assign({}, mainWindow.frameGeometry);
            restoreTarget.x = originalFrame.x;
            restoreTarget.y = originalFrame.y;
            restoreTarget.width = originalFrame.width;
            restoreTarget.height = originalFrame.height;
            mainWindow.frameGeometry = restoreTarget;
            stage = 21;
            return;
        }

        if (stage === 21) {
            ruleLockedWindow.fullScreen = true;
            stage = 22;
            return;
        }

        if (stage === 22) {
            results.ruleLockedWindow = {
                fullscreenEnabled: {
                    actual: Boolean(ruleLockedWindow.fullScreen),
                    moveable: Boolean(ruleLockedWindow.moveable),
                    moveableAcrossScreens: Boolean(ruleLockedWindow.moveableAcrossScreens),
                    resizeable: Boolean(ruleLockedWindow.resizeable),
                    maximizable: Boolean(ruleLockedWindow.maximizable),
                    fullScreenable: Boolean(ruleLockedWindow.fullScreenable)
                }
            };
            ruleLockedWindow.fullScreen = false;
            stage = 23;
            return;
        }

        if (stage === 23) {
            results.ruleLockedWindow.fullscreenDisabled = {
                actual: Boolean(ruleLockedWindow.fullScreen),
                moveable: Boolean(ruleLockedWindow.moveable),
                moveableAcrossScreens: Boolean(ruleLockedWindow.moveableAcrossScreens),
                resizeable: Boolean(ruleLockedWindow.resizeable),
                maximizable: Boolean(ruleLockedWindow.maximizable),
                fullScreenable: Boolean(ruleLockedWindow.fullScreenable)
            };
            var lockedBefore = rectangle(ruleLockedWindow);
            var lockedTarget = Object.assign({}, ruleLockedWindow.frameGeometry);
            lockedTarget.x = lockedBefore.x + 40;
            ruleLockedWindow.frameGeometry = lockedTarget;
            results.ruleLockedWindow.scriptedMoveAttempt = {
                before: lockedBefore,
                requested: {x: lockedTarget.x, y: lockedTarget.y,
                            width: lockedTarget.width, height: lockedTarget.height},
                immediateReadback: rectangle(ruleLockedWindow)
            };
            stage = 24;
            return;
        }

        if (stage === 24) {
            var lockedAfter = rectangle(ruleLockedWindow);
            results.ruleLockedWindow.scriptedMoveAttempt.delayedReadback = lockedAfter;
            results.ruleLockedWindow.scriptedMoveAttempt.accepted =
                lockedAfter.x === results.ruleLockedWindow.scriptedMoveAttempt.requested.x;
            var lockedRestore = Object.assign({}, ruleLockedWindow.frameGeometry);
            lockedRestore.x = results.environment.ruleLockedWindow.frameGeometry.x;
            lockedRestore.y = results.environment.ruleLockedWindow.frameGeometry.y;
            lockedRestore.width = results.environment.ruleLockedWindow.frameGeometry.width;
            lockedRestore.height = results.environment.ruleLockedWindow.frameGeometry.height;
            ruleLockedWindow.frameGeometry = lockedRestore;

            results.preRestartCleanup = {
                activeDesktopId: String(workspace.currentDesktop.id),
                mainWindowDesktopIds: desktopIds(mainWindow),
                fixedWindowDesktopIds: desktopIds(fixedWindow),
                mainWindowGeometry: rectangle(mainWindow),
                desktopsRetainedForRestartCheck: desktopRecords()
            };
            workspace.currentDesktop = betaDesktop;
            results.activeDesktopBeforeRestart = String(workspace.currentDesktop.id);
            finish();
        }
    } catch (error) {
        finish(error);
    }
});

timer.start();
