## Decoder fuzzing (`python3 fuzz_dec.py ../ImageFiles -n 1000`, sanitizer build)

| damage | cases | rejected | same image | failures |
|---|---|---|---|---|
| appended | 1931 | 1931 | 0 | 0 |
| bit flips | 2020 | 2007 | 13 | 0 |
| chunk duplicated | 2008 | 2008 | 0 | 0 |
| chunk removed | 2076 | 2076 | 0 | 0 |
| random byte | 1945 | 1900 | 45 | 0 |
| random run | 2013 | 2002 | 11 | 0 |
| truncated | 2015 | 2015 | 0 | 0 |
| zero run | 1973 | 1970 | 3 | 0 |
| **all** | 15981 | 15909 | 72 | 0 |
