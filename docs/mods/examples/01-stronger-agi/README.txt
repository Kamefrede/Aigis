Stronger Agi: the smallest mod. It changes one number: the Power of the skill Agi.

1. Open data/skills.toml and change 60 (try 40..200; the disc says 40).
2. Run  orpheus-mods check --disc YOUR.iso  (your own Persona 3 FES disc image; read only).
   It prints  Skills.Agi.Power  40 -> 60  and whether this Orpheus can play the change yet.
3. Share it with  orpheus-mods pack  (a zip of your own files only).

Power is the input of the damage formula, not the damage itself. Saves: a changed skill is gameplay, so the game keeps
this mod's saves in their own slots (managed) and never touches your ordinary memory card.
