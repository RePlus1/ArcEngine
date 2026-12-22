// Separate, empty edit scene after the icon checks. No fixture changes are saved.
        const auto rig = place("Camera rig", {0, 0, 0});
        auto subject = place("Orthographic probe", {0, 0, 0});
        scene.addComponent<CameraComponent>(subject);
        check(scene.setParent(subject, rig), "frustum parent");
        const auto original = scene.getComponent<CameraComponent>(subject);
        check(original.orthographicHeight == 10 && original.nearPlane == -1 && original.farPlane == 1 &&
                  original.projectionMode == 0, "frustum default camera");
        // A pure X offset projects back onto the selected icon in a side view.
        const auto player = place("Game control", {40, 40, 0});
        scene.addComponent<CameraComponent>(player, game);
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::SplitRight);
        grid->setChecked(false);
        wait(300);
        const glm::quat identity(1, 0, 0, 0), halfTurn(0, 0, 1, 0);
        auto pose = [&](Entity e, glm::quat q) {
            if (scene.isAlive(e))
                scene.getComponent<TransformComponent>(e).rotation = q;
        };
        auto backdrop = [&](bool light) {
            auto settings = scene.environmentSettings();
            settings.display.overrideBackground = true;
            settings.display.backgroundColor = light ? glm::vec3(.86f) : glm::vec3(.09f);
            check(s.executeCommand(std::make_unique<Arc::Editor::SetSceneEnvironmentCommand>(settings)),
                  "frustum background");
        };
        auto observe = [&](float yaw, float pitch, bool spatialMode, bool perspective) {
            spatial->setChecked(spatialMode);
            auto snap = ctx.viewportCameraSnapshot();
            snap.spatialEditing = spatialMode;
            snap.sceneCameraHeight = 15;
            snap.sceneCameraCenter = {0, 0};
            snap.spatialAngles = {glm::radians(yaw), glm::radians(pitch)};
            snap.spatialPivot = {0, 0, 0};
            snap.spatialDistance = 14;
            snap.spatialOrthographic = !perspective;
            snap.spatialViewPreset = perspective ? SpatialViewPreset::Perspective : SpatialViewPreset::OrthoFree;
            ctx.restoreViewportCameraSnapshot(snap);
        };
        auto take = [&](const char *name, float yaw, float pitch, bool selected = true, bool shown = true,
                        bool spatialMode = true) {
            if (!check(scene.isAlive(subject) && scene.isAlive(player), "frustum fixture alive"))
                return;
            select(selected ? std::optional(subject) : std::nullopt);
            if (icons->isChecked()!=shown) icons->trigger();
            observe(yaw, pitch, true, true);
            scene.getComponent<CameraComponent>(player).projectionMode = 1;
            wait(380);
            const auto prior = shots.names();
            observe(yaw, pitch, spatialMode, false);
            if (!scene.isAlive(player))
                return;
            scene.getComponent<CameraComponent>(player).projectionMode = 0;
            wait(680);
            for (auto *v : {viewport_, gameViewport_})
            {
                const auto file = shots.transition(v->viewportId(),prior);
                const auto image = shots.image(file);
                const auto out = QString::fromLatin1(name) + (v == viewport_ ? "-Scene" : "-Game");
                check(!image.isNull() && image.size() == v->pixelSize() && shots.alias(out,file),
                      "frustum physical capture");
            }
            if (!scene.isAlive(subject))
                return;
            const auto size = viewport_->pixelSize();
            const ViewportMetrics metrics{float(size.width()), float(size.height()), 1.f};
            auto &entry = result["frustum"][name];
            entry["pixels"] = {size.width(), size.height()};
            entry["observerDegrees"] = {yaw, pitch};
            entry["selected"] = selected;
            entry["shown"] = shown;
            if (!spatialMode)
                return;
            // Store only shared geometry projected into the physical capture, never redraw it.
            const auto matrices = cameraMatrices(ctx.spatialCamera(), ctx.spatialCameraWorld(), metrics, false);
            const auto edges = editorCameraFrustum(scene.getComponent<CameraComponent>(subject),
                                                    scene.worldTransform(subject), metrics.width / metrics.height);
            for (const auto &edge : edges)
            {
                const auto a = worldToScreen(matrices, metrics, edge.a);
                const auto b = worldToScreen(matrices, metrics, edge.b);
                if (a && b)
                    entry["edges"].push_back({a->x, a->y, b->x, b->y});
            }
            check(entry["edges"].size() == 12, "frustum projected segments");
        };
        backdrop(false);
        take("Angle", 48, -21);
        take("Side", 90, 0);
        take("Front", 0, 0);
        take("Back", 180, 0);
        take("ReverseObserver", -48, -21);
        pose(subject, halfTurn);
        take("AngleTurn", 48, -21);
        take("SideTurn", 90, 0);
        pose(subject, identity);
        pose(rig, halfTurn);
        take("ParentTurn", 48, -21);
        pose(rig, identity);
        take("Deselected", 48, -21, false);
        const auto hit = point(subject);
        click(hit);
        check(s.selectedEntity() == subject, "frustum click");
        take("Hidden", 48, -21, true, false);
        check(layout().empty(), "frustum invisible layout");
        select();
        click(hit);
        check(s.selectedEntity() != subject, "frustum hidden miss");
        take("Frame2D", 0, 0, true, true, false);
        take("Frame2DOff", 0, 0, true, false, false);
        // A separate perspective fixture leaves the default orthographic camera intact.
        auto perspectiveProbe = original;
        perspectiveProbe.nearPlane = 1;
        perspectiveProbe.farPlane = 5;
        perspectiveProbe.projectionMode = 1;
        const auto orthographicProbe = subject;
        scene.getComponent<TransformComponent>(rig).translation.x = 40;
        subject = place("Perspective probe", {0, 0, 0});
        scene.addComponent<CameraComponent>(subject, perspectiveProbe);
        take("PerspectiveProbe", 48, -21);
        select();
        check(scene.destroyEntity(subject), "frustum remove perspective probe");
        subject = orthographicProbe;
        if (scene.isAlive(rig))
            scene.getComponent<TransformComponent>(rig).translation.x = 0;
        backdrop(true);
        take("LightAngle", 48, -21);
        take("LightSide", 90, 0);
        pose(subject, halfTurn);
        take("LightAngleTurn", 48, -21);
        take("LightSideTurn", 90, 0);
        viewportWorkspace_->setSplitMode(Workspace::SplitMode::Tabs);
