# Loot (MealKit module)

Weighted loot tables with guaranteed drops and bad-luck protection, for [MealKit](https://github.com/MealKit-Engine/MealKit) games. Docs: [docs/index.md](docs/index.md). In the editor, [Modules] > loot > Tables tunes your tables with sliders and shows the drop chances.

```
tools\module.ps1 add -Project <your project> loot
```

Tests (not copied into projects): `cmake -S tests -B build/tests -G Ninja -DMEALKIT_ROOT=<engine> -DMEALKIT_HEADLESS_ONLY=ON`, then build and run `loot_tests`.
To publish: push a `v<version>` tag that matches `version` in `module.txt`, then add `entries/loot.txt` to [MealKit-Modules](https://github.com/MealKit-Engine/MealKit-Modules) in a pull request.

MIT license.
