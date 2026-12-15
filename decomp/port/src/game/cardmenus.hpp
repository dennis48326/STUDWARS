// gameapi gui/gamemenu (port): the library's memory card menus used by Load Game, and the game's save slots.
//
// Library menus (801BB52C), all on the card driver's status (ngc_saveload) and apisave's requests:
//   1012 Load Game: enter 800790C8 (card checks: corrupt file -> 1021, no card -> 1004, unformatted -> 1006,
//        no save file -> 1005), draw 80079604 (title, the three slots through the game's slot hook 800B2E10,
//        Cancel), update 80078A44 (a used slot -> 1013; Cancel / Y -> 1017).
//   1013 Confirm Load? (80079698 / 8007A1E0: Yes = the load request, -> 1014).
//   1014 Loading (8007818C / 8007A288: "Loading game..." until done + 1.5 s, then the result for 1.5 s; a good
//        load sets DAT_80408A30, which the front end turns into the game).
//   1004 no card / wrong device / damaged, 1005 no save data, 1006 unformatted (format?), 1007 formatting,
//   1015 deleting, 1016 / 1017 abort save / load?, 1021 corrupt file (delete?), 1022 format warning,
//   1023 card changed (1.5 s).
//   1018 the boot card check (the logos 8014C20C push it): waits for the driver's first status, then leaves at once
//        with a usable card; else no card / wrong device / damaged / no room (Retry, Continue without Saving,
//        Manage Memory Card), unformatted -> 1006, corrupt file -> 1021 (those set 3 to leave it).
// Texts are the library's English literals (80408AA0..80408B88; nothing replaces them), the slot texts the
// game's text table (700 Game, 753 Empty, 853 Studs). Their sounds (DAT_80408A40..4C) are all -1: none.
#pragma once

namespace lsw {

struct MenuRecord;

void SaveEnter(MenuRecord* m);          // 80076CF0
void SaveDraw(MenuRecord* m);           // 80079198
void SaveUpdate(MenuRecord* m);         // 800798EC
void ConfirmSaveEnter(MenuRecord* m);   // 8007907C
void ConfirmSaveDraw(MenuRecord* m);    // 80077D54
void ConfirmSaveUpdate(MenuRecord* m);  // 80079FA0
void SavingDraw(MenuRecord* m);         // 80077E9C
void SavingUpdate(MenuRecord* m);       // 8007A044
void CreateFileDraw(MenuRecord* m);     // 80077C34
void CreateFileUpdate(MenuRecord* m);   // 80079D48
void CreatingDraw(MenuRecord* m);       // 800778F0
void CreatingUpdate(MenuRecord* m);     // 80079EBC
void LoadEnter(MenuRecord* m);          // 800790C8
void LoadDraw(MenuRecord* m);           // 80079604
void LoadUpdate(MenuRecord* m);         // 80078A44
void ConfirmLoadDraw(MenuRecord* m);    // 80079698
void ConfirmLoadUpdate(MenuRecord* m);  // 8007A1E0
void LoadingDraw(MenuRecord* m);        // 8007818C
void LoadingUpdate(MenuRecord* m);      // 8007A288
void BootCardEnter(MenuRecord* m);      // 8007917C
void BootCardDraw(MenuRecord* m);       // 800783B8
void BootCardUpdate(MenuRecord* m);     // 80078B5C
void SaveNoCardDraw(MenuRecord* m);    // 1002 (80077340)
void SaveNoCardUpdate(MenuRecord* m);  // 1002 (80079A30)
void SaveNoRoomDraw(MenuRecord* m);    // 1003 (80077480)
void SaveNoRoomUpdate(MenuRecord* m);  // 1003 (80079B58)
void NoCardDraw(MenuRecord* m);         // 8007922C
void NoCardUpdate(MenuRecord* m);       // 80079AC4
void NoSaveDraw(MenuRecord* m);         // 80079304
void NoSaveUpdate(MenuRecord* m);       // 80079BDC
void CorruptCardDraw(MenuRecord* m);    // 80077AD4
void CorruptCardUpdate(MenuRecord* m);  // 80078658
void FormattingDraw(MenuRecord* m);     // 800775B4
void FormattingUpdate(MenuRecord* m);   // 80079E28
void DeletingDraw(MenuRecord* m);       // 80077770
void DeletingUpdate(MenuRecord* m);     // 8007890C
void AbortSaveDraw(MenuRecord* m);      // 8007975C
void AbortSaveUpdate(MenuRecord* m);    // 8007A388
void AbortLoadDraw(MenuRecord* m);      // 80079824
void AbortLoadUpdate(MenuRecord* m);    // 8007A3E8
void CorruptFileDraw(MenuRecord* m);    // 800794E8
void CorruptFileUpdate(MenuRecord* m);  // 800787B4
void FormatWarnDraw(MenuRecord* m);     // 80079434
void FormatWarnUpdate(MenuRecord* m);   // 80079C48
void CardChangedEnter(MenuRecord* m);   // 80079188
void CardChangedDraw(MenuRecord* m);    // 800793C0
void CardChangedUpdate(MenuRecord* m);  // 80079F68

// 800B2E10 (the game's slot hook, PTR_80408A5C): the slots across at y, each by 800B02F0.
void SlotsDraw(float y, MenuRecord* m);

}  // namespace lsw
