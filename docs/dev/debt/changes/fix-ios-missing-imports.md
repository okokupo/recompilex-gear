# TechnicalDebt

## add Functional

- [PlanLink](../../tools/ios/probe/LinkInputs.cpp) (iOS link inputs) - an import that no RecompileX library exports and the phone's libSystem lacks, usually a PS5 function NID with no name yet, is bound to a generated stub that stops the game through `NotImplemented_nid_no_patch` with the NID, so the game library loads and the game runs until it calls it. A data import gets a function address instead of data. The PC route (`convert_game.py`) has no libSystem to check: it stubs such an import only when its name, without the leading underscore, is 11 base64url characters, and still binds any other to libSystem, which fails at load. Closes when: every import a converted game needs is exported by a RecompileX library.
