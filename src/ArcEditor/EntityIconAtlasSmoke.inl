// Extra UI-045 probes in the disposable 9W fixture, after the historical captures.
        auto drag = [&](QPointF from, QPointF to, Qt::KeyboardModifiers mods) {
            auto send = [&](QEvent::Type type, QPointF p, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, p, viewport_->mapToGlobal(p), button, buttons, mods);
                QApplication::sendEvent(viewport_, &event);
            };
            send(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
            if (mods.testFlag(Qt::ShiftModifier))
                check(ctx.selectionRectangle.has_value(), "atlas marquee moving");
            send(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        };
        for (int mode : {0, 1, 2})
        {
            view(mode);
            select();
            wait(200);
            auto p = point(normal);
            const auto inside = p + QPointF(-15.5, -15.5);
            const auto outside = p + QPointF(-16.5, -15.5);
            result["edge"][std::to_string(mode)] = {p.x(), p.y(), inside.x(), inside.y(), outside.x(), outside.y()};
            click(inside);
            check(s.selectedEntity() == normal, "atlas transparent corner");
            select();
            click(outside);
            const auto below = s.selectedEntity();
            icons->trigger();
            select();
            click(outside);
            check(s.selectedEntity() == below && (!mode || below == mesh), "atlas outside matches hidden");
            select();
            click(inside);
            check(s.selectedEntity() != normal && (!mode || s.selectedEntity() == mesh), "atlas hidden corner");
            icons->trigger();
        }
        scene.getComponent<CameraComponent>(normal).projectionMode = 0;
        const auto plain = capture(0, true, false, "Normal");
        const auto hovered = capture(0, true, false, "Hover", {}, point(normal));
        check(plain[0] == hovered[0], "atlas hover unchanged");
        for (const auto &icon : layout())
        {
            const auto r = icon.rect;
            result["atlas"].push_back({{"entity", scene.entityName(icon.entity)}, {"kind", int(icon.kind)},
                {"enabled", icon.enabled}, {"rect", {r.x, r.y, r.z, r.w}}});
        }
        auto portrait = [&](Entity e, EntityIconKind kind, const char *name, const QImage *reference = nullptr) {
            select();
            const auto center = point(e, kind);
            if (reference && qEnvironmentVariableIsSet("ARC_ICON_HOVER_CHECK"))
            {
                const auto over = capture(0, true, false, QString::fromLatin1(name) + "Hover", {}, center);
                check(!over[0].isNull() && over[0] == *reference, "atlas hover Scene unchanged");
                check(over[1] == plain[1], "atlas hover Game unchanged");
                check(point(e, kind) == center && !s.selectedEntity(), "atlas hover stationary and unselected");
            }
            click(center);
            if (reference && qEnvironmentVariableIsSet("ARC_ICON_HOVER_CHECK"))
                result["hover"][name] = {{"center", {center.x(), center.y()}}, {"target", scene.entityName(e)},
                                         {"hit", s.selectedEntity() == e}};
            check(s.selectedEntity() == e, "atlas center");
            const auto selected = capture(0, true, false, QString::fromLatin1(name), e);
            check(selected[1] == plain[1], "atlas Game isolated");
        };
        portrait(mainCam, EntityIconKind::Camera, "Primary", &plain[0]);
        portrait(bulb, EntityIconKind::PointLight, "Point", &plain[0]);
        portrait(sun, EntityIconKind::DirectionalLight, "Directional", &plain[0]);
        portrait(spot, EntityIconKind::SpotLight, "Disabled", &plain[0]);
        portrait(both, EntityIconKind::Camera, "MixedMesh");
        capture(0, false, false, "MixedMeshOff", both);
        capture(1, true, false, "MixedSpatial", both);
        scene.getComponent<LightComponent>(spot).enabled = true;
        const auto lit = capture(0, true, false, "Enabled");
        check(lit[0] != plain[0], "atlas enabled contrast");
        portrait(spot, EntityIconKind::SpotLight, "Spot", &lit[0]);
        scene.addComponent<LightComponent>(sprite).type = 1;
        scene.getComponent<TransformComponent>(sprite).translation.x = 2.55f;
        capture(0, true, false, "MixedSprite", sprite);
        capture(0, false, false, "MixedSpriteOff", sprite);
        scene.removeComponent<LightComponent>(sprite);
        scene.getComponent<TransformComponent>(sprite).translation.x = 1.5f;
        scene.getComponent<LightComponent>(spot).enabled = false;
        select();
        if (!icons->isChecked()) icons->trigger();
        auto center = point(normal);
        drag(center - QPointF(39, 39), center + QPointF(39, 39), Qt::ShiftModifier);
        auto selection = s.selectedEntities();
        check(!ctx.selectionRectangle && std::ranges::find(selection, mesh) != selection.end(), "atlas marquee mesh");
        select(mesh);
        viewport_->setSpatialTool(0, -1);
        const auto before = scene.getComponent<TransformComponent>(mesh).translation;
        const auto count = s.commandHistory().undoCount();
        drag(center, center + QPointF(18, 12), Qt::NoModifier);
        check(s.selectedEntity() == mesh && scene.getComponent<TransformComponent>(mesh).translation != before,
              "atlas move handle beats camera");
        if (s.commandHistory().undoCount() > count)
            check(s.undo() && scene.getComponent<TransformComponent>(mesh).translation == before, "atlas move undo");
        select();
        const auto overlap = place("Overlapping point", {-1.55f, 1.2f, 0});
        scene.addComponent<LightComponent>(overlap).type = 1;
        click(point(normal));
        check(s.selectedEntity() == (normal.id < overlap.id ? overlap : normal), "atlas equal depth order");
        select();
        scene.getComponent<TransformComponent>(overlap).translation.z = .4f;
        view(2);
        wait(150);
        click(point(normal));
        check(s.selectedEntity() == overlap, "atlas front wins");
        select();
        check(scene.destroyEntity(overlap), "atlas remove overlap");
        scene.getComponent<TransformComponent>(mesh).scale = glm::vec3(.45f);
        capture(0, false, false, "SmallOff");
        capture(0, true, false, "SmallOn");
        scene.getComponent<TransformComponent>(mesh).scale = glm::vec3(1.45f);
        scene.getComponent<CameraComponent>(normal).projectionMode = 1;
