# Sample project migration

The Stage 3.5 migration moved the self-contained runtime regression scene from
`assets/scenes` into this example project.

- Migrated: `runtime_regression.arcscene` and its `.meta` sidecar.
- Preserved UUID: `8e265923-018c-e94f-c152-b7be3314e10a`.
- External asset references: none; both sprites use `none` textures.
- Not migrated: `assets/scenes/test.arcscene` and the untracked Kenney assets,
  because that working scene references user-owned texture UUIDs.
- Not migrated: `assets/shaders`; these are engine build resources, not game
  project assets.

The original tracked scene remains recoverable from Git history after this
migration is committed.
