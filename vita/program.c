/* What differs between the package's programs, one for each kind of ROM (vita_right_program). */
const char ct_program_file[] = CT_PROGRAM;

/* vita-elf-create puts 3.7 KB of its own between the code's end and the data's page, and fails ("segment 1 overlaps") when
 * the code happens to end too near it: some more here moves it (scripts/build.sh tries). */
#if VITA_GAP
__attribute__((used)) const char vita_gap[VITA_GAP] = {1};
#endif
