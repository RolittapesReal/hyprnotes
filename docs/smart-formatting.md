# Smart formatting

Smart formatting is opt-in and available from 0.7. Enable it in **Settings → Notes**. From 0.8, mode and fixed-rule changes stay pending until **Apply**; **Discard** cancels those edits. See [Settings](settings.md). It is Off by default, works in Visual mode after about two seconds without typing, and leaves Source mode literal.

Start with this example, typing each line rather than pasting:

```text
Tasks:
Call the dentist
Email Sam
```

After a pause, the two tasks become a checklist. A faint highlight marks the changed text, and a compact **Keep / Undo / Dismiss** row appears beneath the passage. The wording and cursor stay where you left them. **Keep** confirms the choice, **Undo** reverses its formatting, and **Dismiss** closes the hint without teaching a preference. The highlight clears with the hint and is never saved into the note.

The row follows the passage when you scroll. Feedback and highlighting hide while Find/Replace is open. Closing Find makes the pending feedback available again. If it would cover later text or will not fit in a small window, it moves to a left-aligned row below the editor. In narrow windows these actions use check, undo and close icons with tooltips and accessible names. Press F6 from the editor to focus feedback. Tab and Shift+Tab move between its available controls, Space activates one, and Escape or F6 returns to typing. In a checklist, ordinary Tab still indents the item.

In very short sticky windows, feedback and the formatting toolbar share the same control space. A new proposal or F6 from the editor reveals feedback; opening the formatting toolbar temporarily hides its buttons while retaining the proposal and highlight. From the toolbar, Escape returns to typing; F6 can then focus feedback. Larger windows can show both rows.

You can continue typing before deciding. Feedback Undo preserves later text and refuses to reverse a passage that has changed in a way it cannot safely separate. Ordinary editor Undo and Redo are also available. After an explicit formatting correction, the unchanged passage is left alone for that editing session; editing that passage can make it eligible again.

## Choose a mode

| Mode | Behavior |
| --- | --- |
| Off | No automatic formatting or learning. This is the default. |
| Basic | Uses built-in choices and your fixed rules. It neither reads learned preferences to choose styles nor records new learning. |
| Personalized | Uses the same structural patterns, with preferences from Keep, feedback Undo and explicit manual formatting. |
| Explore | Usually follows Personalized, but once per four eligible opportunities in an editor session can try an unfamiliar compatible style. |

Personalized and Explore share preferences. Ignoring or dismissing a hint is neutral. Once applied, switching to Basic stops learning, including feedback on an earlier change. A change made in Basic never becomes a training example just because you later switch modes.

## Patterns it recognizes

Use a short label ending in a colon, followed by at least two short, nonempty plain-text lines. Labels are case-insensitive.

| Label | Built-in result |
| --- | --- |
| Tasks, Task list, Todo, To-do, Actions, Action items | Checklist for the following lines |
| Steps, Procedure, Instructions | Numbered list for the following lines |
| Items, Ingredients, Packing list | Bulleted list for the following lines |
| Quote, Quotation | Quote for the following lines |
| Important, Note, Remember | Bold label |
| Another short label, such as Overview | Level-two heading for the label |

Headings can use levels one through six. Compatible alternatives include bullet or numbered items, checklist or bulleted tasks, numbered or checklist steps, and bold or italic emphasis. Existing indentation can produce a shallow nested list. This version does not infer tables, rewrite sentences, or try every Markdown construct.

Each recognition attempt examines at most eight nearby blocks and 4,096 UTF-16 text units. It leaves code, existing complex formatting, selections and ambiguous patterns alone. Opening or pasting a note, assistant edits, plugin changes and history replay do not start the timer. Find/Replace, composition in progress, inactive windows and protected editors also prevent automatic changes.

## Fixed rules

Under Smart formatting, choose a context and style, then add a rule. For example, enforce **Heading 3** for **Sections**, or prohibit **Numbered list** for **Items**. “Any context” is available for prohibitions. Uncheck a rule to pause it; remove it to delete it. Up to 16 rules are supported, and contradictory active rules cannot be saved.

Fixed rules take priority over learned preferences and Explore. They apply to recognized, eligible passages; they do not rewrite your library or repeatedly override a manual correction. Learning never changes the rules themselves. Turning the feature Off also stops fixed-rule formatting.

## Learning data and note contents

The learning store contains 78 bounded numeric preference scores, 78 seen-style flags and one bounded observation phase, alongside the selected mode and fixed rules. Scores come from explicit feedback and manual formatting; older scores gradually lose weight. Learning stores no note samples, filenames, typing timeline or text-derived identifiers. It makes no model calls or network requests.

Temporary passage text and formatting anchors in memory let feedback Undo check that it is safe; these are separate from learned preferences and are not a second note archive. Normal note saving and editor recovery still follow the app’s existing behavior.

**Reset learned preferences** clears scores and seen-style history immediately while keeping your mode and fixed rules. This is a separate clearing action; Discard cannot restore the cleared learning. Feedback from before a reset cannot repopulate the cleared preferences. Turning the feature Off stops it but retains preferences for later use.

For checked workflows and remaining accessibility and platform limits, see [testing.md](testing.md). Try smart formatting in a disposable note before enabling it for daily work.
