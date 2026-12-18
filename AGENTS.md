# Agent notes

- Before editing, read `Documentation/AGENT_HANDOFF.md`: it lists which agent (Cursor or Claude Code) owns which files, what is uncommitted, and open requests. Update your own section before stopping.
- Do not run plugin rebuilds (nmake/qmake/vcvars); the user builds locally.
- UI numeric fields use `EffectSliderRow` / `EffectDoubleSliderRow` (see `.cursor/rules`).
