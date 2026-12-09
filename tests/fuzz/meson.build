fuzz_c_args = ['-fsanitize=fuzzer,address,undefined']
fuzz_link_args = ['-fsanitize=fuzzer,address,undefined']

executable('fuzz_xcursor', 'fuzz_xcursor.c',
  include_directories: inc,
  c_args: fuzz_c_args,
  link_args: fuzz_link_args,
  install: false)

executable('fuzz_utf8', 'fuzz_utf8.c',
  include_directories: inc,
  c_args: fuzz_c_args,
  link_args: fuzz_link_args,
  install: false)

executable('fuzz_xrm', 'fuzz_xrm.c',
  include_directories: inc,
  dependencies: [x_headers],
  link_with: libx11,
  c_args: fuzz_c_args,
  link_args: fuzz_link_args,
  install: false)
