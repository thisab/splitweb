# Expected decoding of the draft 0.5 vectors (hand-derived from D9-PROTOCOL-0.5)

Frames are numbered from 1, as in the reference descriptions. "valid" means no problem for that frame.

| Vector | Expected |
|---|---|
| 01_version_0.4_refused | server preamble 0.5, status 1 VERSION_UNSUPPORTED, reason "client 0.4 not supported; server speaks 0.5"; no frames; 0 problems (a refusal is a valid stream) |
| 02_regions_interaction | #1 BEGIN_DOCUMENT rev 1 cost 265; #2 LINK target 101 text URL; #3 BUTTON SUBMIT target 102; #4 CHECKBOX CHECKED, RADIO target 103; #5 TEXT_INPUT TEXT_ENTRY target 104 text "café"; #6 TEXT_INPUT MULTILINE, TRUNCATED, LOSSY target 105, 16-byte text with CR LF; #7 TEXT_INPUT PASSWORD target 106, empty text; #8 SELECT target 107; #9 END_DOCUMENT 7 objects; cost equal; 0 problems |
| 03_regions_invalid | #2 PASSWORD with text; #3 BUTTON with text; #4 text over 1024 bytes; #5 reserved CHECKBOX flag bit; #6 action does not match kind; #7 target_node 0 with INTERACTION; #8 END_DOCUMENT 6 objects; cost 1224 equal; 6 problems |
| 04_click | #1 rev 3 layer 0 (120.5, 2040.25) seq 1 target 102 scroll (0, 1800); #2 layer 1 (30, 15) seq 2 target 107; #3 rev 4 seq 9 target 101 scroll (0, 0); 0 problems |
| 05_click_invalid | #1 valid; #2 seq not greater; #3 seq 0; #4 reserved flag; #5 reserved button; #6 negative scroll; #7 short payload (30 bytes); 6 problems |
| 06_input_text | #1 seq 1 target 104 "café"; #2 seq 2 SUBMIT "pentium mmx"; #3 seq 3 target 105, line break; #4 rev 2 seq 4 empty text; 0 problems |
| 07_input_text_invalid | #1 valid seq 1; #2 over 1024 bytes; #3 control byte; #4 LF without CR; #5 CR without LF; #6 0x7F; #7 reserved flag bit; #8 reserved byte; #9 target_node 0; #10 seq 1 not greater than 1 (violations #2-#9 do not count); 9 problems |
| 08_results | #1 BEGIN rev 2; #2 SCROLL_TO RESTORE rev 2; #3 BUTTON target 102; #4 END; #5 seq 1 REFRESHED rev 2; #6 seq 2 NO_CHANGE; #7 seq 3 STALE rev 2; #8 BEGIN rev 3; #9 END; #10 seq 4 NAVIGATED rev 3; #11 seq 6 BUSY; 0 problems |
| 09_results_invalid | #2 result inside a document; #4 valid seq 3 NO_CHANGE; #5 reserved outcome; #6 reserved flag bit; #7 seq 0; #8 seq 3 not greater than 3; 5 problems |
| 10_scroll_restore | #2 RESTORE valid; #4 RESTORE outside a document; #6 RESTORE with a position; #9 RESTORE with a url; #13 second SCROLL_TO in one document; 4 problems |
| 11_without_interaction_c2s | #1 valid; #2 seq without INTERACTION; #3 target_node without INTERACTION; #4 INPUT_TEXT without feature 13 (fatal); 3 problems |
| 12_without_interaction_s2c | #2 valid LINK; #3 BUTTON without INTERACTION; #5 INTERACTION_RESULT without feature 13 (fatal); 2 problems |
