# Expected decoding of the draft 0.5 vectors

Hand-derived from `docs/d/D9-PROTOCOL-0.5.md` as revised by the pre-freeze review (D-193), with the final
corrections of D-194 (result flag NOT_SUBMITTED: vectors 08 and 09). **Not yet verified by any
decoder.**

## What has been checked, and what has not

| Level | What it shows | Status for these vectors |
|---|---|---|
| Assembly validity | each `.bin` is exactly the assembly of its `.vec` (`vecasm --check`) | all 15 pass |
| Arithmetic of the sources | `BEGIN_DOCUMENT.cost` equals 32 per object plus region text; object counts equal `END_DOCUMENT`'s; frame numbers below match `vecasm --list` | checked by a throwaway script during the review, not kept |
| Decoder conformance | a 0.5 decoder reports exactly the problems listed below, and nothing else | **not verified**: no 0.5 decoder exists. On merge, `refclient/decode.py` implements 0.5, and its `.txt` output is reviewed against the specification, not adjusted to it |
| Session conformance | rules that need both directions or the browser's state (D9-PROTOCOL-0.5, "Conformance") | not covered by vectors; host tests at implementation |

## Conventions

- Frames are numbered from 1, as in the reference descriptions. "valid" means no problem for that frame.
- Several faults may share one stream. The decoder reports each and continues. A faulty frame is ignored for the
  checks of later frames: it does not raise the last `seq`, and it does not count as a result or as a document. A real
  peer stops at the first fault, since every violation is fatal.
- "(fatal)" marks the faults that also end a real session before decoding, such as a feature message without the
  feature. The decoder still reports them as one problem.

## Expectations

| Vector | Expected |
|---|---|
| 01_version_0.4_refused | server preamble 0.5, status 1 VERSION_UNSUPPORTED, reason "client 0.4 not supported; server speaks 0.5"; no frames; 0 problems (a refusal is a valid stream) |
| 02_regions_interaction | #1 BEGIN_DOCUMENT rev 1 cost 265; #2 LINK target 101 text URL; #3 BUTTON SUBMIT target 102; #4 CHECKBOX CHECKED, RADIO target 103; #5 TEXT_INPUT TEXT_ENTRY target 104 text "café"; #6 TEXT_INPUT MULTILINE, TRUNCATED, LOSSY target 105, 16-byte text with CR LF (a TRUNCATED value is a prefix of any length); #7 TEXT_INPUT PASSWORD target 106, empty text; #8 SELECT target 107; #9 END_DOCUMENT 7 objects; cost equal; 0 problems |
| 03_regions_invalid | #2 PASSWORD with text; #3 BUTTON with text; #4 text over 1024 bytes; #5 reserved CHECKBOX flag bit; #6 action does not match kind; #7 target_node 0 with INTERACTION; #8 CR LF without MULTILINE; #9 LF without CR; #10 control byte 0x01; #11 byte 0x81 undefined in windows-1252; #12 LINK text not ascii; #13 END_DOCUMENT 11 objects; cost 1417 equal; 11 problems |
| 04_click | #1 rev 3 layer 0 (120.5, 2040.25) seq 1 target 102 scroll (0, 1800); #2 layer 1 (30, 15) seq 2 target 107; #3 rev 4 seq 9 target 101 scroll (0, 0); 0 problems |
| 05_click_invalid | #1 valid seq 5; #2 seq 5 not greater than 5; #3 seq 0; #4 reserved flag; #5 reserved button; #6 negative scroll; #7 target_node 0 with INTERACTION; #8 short payload (30 bytes); 7 problems |
| 06_input_text | #1 seq 1 target 104 "café"; #2 seq 2 SUBMIT "pentium mmx"; #3 seq 3 target 105, line break; #4 rev 2 seq 4 empty text; #5 seq 5 "€ 5"; 0 problems |
| 07_input_text_invalid | #1 valid seq 1; #2 over 1024 bytes; #3 control byte; #4 LF without CR; #5 CR without LF; #6 0x7F; #7 0x81 undefined; #8 reserved flag bit; #9 reserved byte; #10 target_node 0; #11 seq 1 not greater than 1; 10 problems |
| 08_results | #1 BEGIN rev 1; #2 BUTTON 102; #3 END; #4 BEGIN rev 2 SAME_PAGE; #5 SCROLL_TO RESTORE rev 2; #6 BUTTON 102; #7 END; #8 seq 1 REFRESHED rev 2; #9 seq 2 NO_CHANGE rev 2; #10 seq 3 STALE rev 2; #11 BEGIN rev 3 SAME_PAGE; #12 RESTORE rev 3; #13 END; #14 seq 4 STALE rev 3; #15 seq 5 REFUSED rev 3; #16 SCROLL_TO FRAGMENT rev 3 (0, 600) url "…#part"; #17 seq 6 NAVIGATED rev 3; #18 BEGIN rev 4 "…/done"; #19 END; #20 seq 7 NAVIGATED rev 4; #21 seq 8 SUPERSEDED rev 4; #22 ERROR 7 non-fatal; #23 seq 9 FAILED rev 4; #24 seq 10 NO_CHANGE NOT_SUBMITTED rev 4; 0 problems |
| 09_results_invalid | #2 result inside a document; #4 valid seq 3 NO_CHANGE rev 1; #5 reserved outcome 7; #6 reserved flag bit 1; #7 seq 0; #8 seq 3 not greater than 3; #9 revision 2 is not the latest completed (1); #10 REFRESHED without a document since the previous result; #13 REFRESHED after a document without SAME_PAGE; #14 valid seq 9 NO_CHANGE rev 2; #15 NAVIGATED without a document or fragment since the previous result; #16 NOT_SUBMITTED with STALE; 10 problems |
| 10_scroll_restore | #1 SAME_PAGE on the first document; #4 RESTORE valid; #6 RESTORE outside a document; #8 RESTORE in a document without SAME_PAGE; #11 RESTORE with a position; #14 RESTORE with a url; #18 second SCROLL_TO in one document; 6 problems |
| 11_without_interaction_c2s | #1 valid (seq 0, target 0); #2 seq without INTERACTION; #3 target_node without INTERACTION; #4 INPUT_TEXT without feature 13 (fatal); 3 problems |
| 12_without_interaction_s2c | #2 valid LINK, target 0; #3 BUTTON without INTERACTION; #5 SAME_PAGE without INTERACTION; #6 RESTORE without INTERACTION; #8 INTERACTION_RESULT without feature 13 (fatal); 4 problems |
| 13_feature_requires_scroll | preamble 0.5; #1 HELLO, FEATURES [STICKY_LAYERS, INTERACTION]: INTERACTION without SCROLL_POSITION, which it requires; 1 problem |
| 14_input_text_utf8 | #1 valid seq 1 "café", CR LF, "€ 5"; #2 truncated sequence; #3 overlong form; #4 surrogate; #5 C1 control U+0085; #6 byte 0xFF; 5 problems |
| 15_region_values_total | #1 BEGIN rev 1 cost 16929; #2–#17 TEXT_INPUT values of 1024 bytes (16384 in all), valid; #18 one byte more: values over 16384 bytes in one document; #19 END 17 objects; cost equal; 1 problem |
