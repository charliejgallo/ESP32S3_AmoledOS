# Writing the crossword lexicon

The lexicon feeds a generator that fills **5x5 mini crosswords** (like the
NYT Mini) for a smartwatch app, one puzzle a day, in Spanish, English and
German. The generator only uses words from the lexicon, and every word comes
with its clue, so **the clue quality is the puzzle quality**. Everything here
is original writing for this project (MIT licence): do not copy clues from
any existing crossword, dictionary or website.

## The file

Plain UTF-8 text, one entry per line, a TAB between the fields:

    WORD<TAB>clue

- `WORD`: upper case, exactly the requested length, letters only.
  - Spanish: A-Z and Ñ. No accents on the answer (CAFÉ -> CAFE, ÁRBOL ->
    ARBOL, PINGÜINO -> PINGUINO), Ñ stays (AÑO, NIÑO).
  - English: A-Z.
  - German: A-Z, with the crossword convention Ä -> AE, Ö -> OE, Ü -> UE,
    ß -> SS (BÄR -> BAER, FUSS -> FUSS, MÖWE -> MOEWE). The length counts
    the converted spelling (BAER is a 4-letter word).
- `clue`: in the same language, with proper spelling (accents, umlauts, ñ,
  ß, capital letters as the language wants them). **At most 45 characters.**
  No trailing full stop. Spanish clues may start with a capital and may use
  ¿? for questions; keep them short.
- No duplicate words. No blank lines, no comments, no header.

## What makes a good entry

- **Common, well-known words** that an ordinary adult knows: nouns, verbs,
  adjectives, adverbs, plurals of nouns, a few common verb forms. Words with
  everyday letters fill grids best, so favour them, but keep variety.
- About a quarter may be inflected forms (plurals, a verb form), clued in
  the same form: a plural answer gets a plural clue, a past tense answer a
  past tense clue.
- Allowed proper nouns: only very well-known geography (countries,
  capitals, big rivers, seas, mountain ranges, continents) and only a few.
  No people's names, no brands, no fictional characters.
- **Never**: abbreviations, acronyms, symbols, prefixes or suffixes, roman
  numerals, obscure "crosswordese", archaic or very regional words, foreign
  words not used in the language, slang, anything vulgar, sexual, about
  drugs, slurs or insults, violence as entertainment, politics, religion as
  a debate, illness or death treated lightly, anything that could upset a
  child or a grandparent. When in doubt, leave the word out.

## What makes a good clue

- **Correct and unambiguous enough**: the answer must clearly fit, and it
  must be the most natural answer of that length. "Felino doméstico" for
  GATO is good; "Animal" for GATO is too vague.
- **Never contains the answer or a word of the same root** (not "Muy
  frío" for FRIO, not "Act of baking" for BAKE).
- Short and natural, easy to medium difficulty: definitions, synonyms,
  "___ blank" fill-ins (`Pan ___ (de molde)`, `___ and seek`) and light
  wordplay are all fine. Vary the style.
- Factually right. If a fact can be doubted (dates, numbers, records),
  choose another clue.

## Self-check before finishing

Run a small check over your own file (python3 is available): every line has
exactly two fields, the word has the exact length and only the allowed
letters, no duplicates, every clue is at most 45 characters and does not
contain the word. Fix what it finds. Then read through the whole list once
more for clue correctness and taste, and remove anything doubtful.
