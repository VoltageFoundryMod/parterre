const char *help_txt = "\n\
midi (port: \"usb\", \"trs\" ...; left out: midi_dest's ports)\n\
  event_midi(byte1, byte2, byte3, port)\n\
  midi_out(msg, port)\n\
  midi_note_on(note, vel, ch, port)\n\
  midi_note_off(note, vel, ch, port)\n\
  midi_cc(cc, val, ch, port)\n\
  midi_dest(port, ...)   default ports (\"all\"); returns them\n\
  event_sysex(bytes, port)   a whole sysex, F0 to F7, as a string\n\
  midi_sysex(bytes, port)\n\
clock\n\
  clock_internal(bpm, port)   F8 sent from C; false stops it\n\
  clock_bpm()   the received clock's tempo, and its port\n\
  event_transport(state, port)   \"start\", \"stop\", \"continue\"\n\
metro\n\
  m = metro.init(callback, time_sec, count_optional)\n\
  m:start(time_optional, count_optional)\n\
  m:stop()\n\
  m.time = 0.1\n\
  metro.free(m.id)\n\
  metro.free_all()\n\
slew\n\
  id = slew.new(callback, start_val, end_val, time_sec)\n\
  slew.to(id, end_val, time_optional)\n\
  slew.freeze(id)\n\
  slew.allfreeze()\n\
  slew.stop(id)\n\
  slew.allstop()\n\
pset\n\
  pset_init(name)\n\
  pset_write(index, table)\n\
  table = pset_read(index)\n\
  pset_delete(index)\n\
utils\n\
  dostring(lua_command)\n\
  get_time()\n\
  ps(formatted_string, ...)\n\
  pt(table_to_print)\n\
  clamp(n, min, max)\n\
  round(n, quant)\n\
  linlin(n, slo, shi, dlo, dhi)\n\
  wrap(n, min, max)\n\
system\n\
  device_id()\n\
  device_features()   {api, ports, sysex, ...}: what's there\n\
  device_version()\n\
  ls()\n\
  cat(file)\n\
  rm(file)\n\
  mem()\n\
  gc()\n\
  require(file)\n\
  first(file)\n\
";
