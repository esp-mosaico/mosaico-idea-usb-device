// SPDX-License-Identifier: Apache-2.0
// Included in PORT's generated copy of the pinned TinyUSB video class.
static bool _init_vs_configuration(videod_streaming_interface_t *stm) {
  stm->state = VS_STATE_PROBING;
  stm->max_payload_transfer_size = 0;
  video_probe_and_commit_control_t *param = &stm->probe_commit_payload;
  tu_memclr(param, sizeof(*param));
  // GET_DEF resolves one unset field per call: format, frame, then interval.
  // Initial GET_CUR must already describe the advertised default frame, even
  // when multiple frames are available and no SET_CUR has occurred yet.
  for (uint_fast8_t i = 0; i < 3; ++i) {
    TU_VERIFY(_negotiate_streaming_parameters(stm, VIDEO_REQUEST_GET_DEF, param));
  }
  return _update_streaming_parameters(stm, param);
}
