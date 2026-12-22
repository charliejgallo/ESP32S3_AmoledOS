"""The materials: name, colour, shine (0..1: how white the highlight gets).
The first eight are repainted for each racer (C_* in mj_model.h)."""
MATS = [
    # repainted
    ('paint1', 0xE02A20, 0.9), ('paint2', 0xF4F4F0, 0.9), ('paint3', 0x202428, 0.6), ('suit1', 0x1C2030, 0.25),
    ('suit2', 0xF07818, 0.25), ('helmet', 0xF4F4F0, 0.9), ('number', 0xFFFFFF, 0.1), ('trim', 0xE8C020, 0.5),
    # fixed
    ('black', 0x16181C, 0.35), ('rubber', 0x24262A, 0.1), ('metal', 0xA8B0B8, 0.9), ('visor', 0x101828, 1.0),
    ('skin', 0xC98A62, 0.1), ('seat', 0x2A2C32, 0.3), ('glass', 0x20384A, 1.0), ('white', 0xF2F2EE, 0.4),
    ('cream', 0xE8DFC8, 0.2), ('wood', 0x9A7148, 0.05), ('woodd', 0x6B4A2C, 0.05), ('woodl', 0xBE9566, 0.05),
    ('thatch', 0xB99A5A, 0.0), ('red', 0xD0281E, 0.4), ('orange', 0xF07A14, 0.4), ('yellow', 0xF6C81C, 0.4),
    ('green', 0x2E8B4A, 0.2), ('blue', 0x1F5FB0, 0.4), ('navy', 0x1A2C50, 0.4), ('teal', 0x2AA6A0, 0.4),
    ('grey', 0x80868C, 0.2), ('dgrey', 0x4A5056, 0.2), ('lgrey', 0xBCC2C6, 0.2), ('rust', 0x8A4A2C, 0.05),
    ('rock', 0x77706A, 0.0), ('rockd', 0x524C4A, 0.0), ('rockl', 0x9A9288, 0.0), ('sand', 0xE2CC98, 0.0),
    ('sail', 0xF6F4EC, 0.05), ('sailc', 0xE85A3C, 0.05), ('roof', 0xB4513A, 0.05), ('stone', 0xA39C8E, 0.0),
    ('lamp', 0xFFF2B0, 0.0), ('ice', 0xD8ECF4, 0.6), ('leaf', 0x3E7D32, 0.0), ('leafd', 0x28582A, 0.0),
    ('lava', 0xFF6A1C, 0.0), ('concrete', 0x9C9A94, 0.0), ('cont1', 0x2E6FA8, 0.1), ('cont2', 0xB8442E, 0.1),
    ('cont3', 0x3E8A5A, 0.1), ('cont4', 0xD8A030, 0.1), ('hullred', 0x7E2A22, 0.15), ('feather', 0xF4F4F2, 0.0),
]
IDX = {m[0]: i for i, m in enumerate(MATS)}
