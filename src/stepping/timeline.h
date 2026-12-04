// From Source 1's time line to the stepped source's and back. Port of
// python/vsg_core/correction/stepping/timeline.py.
//
// A delay of +X ms means the source's content comes X ms early against
// Source 1: what Source 1 has at ref_time is in the source's file at
// ref_time - X / 1000. Every such sum in the stepping code goes through
// these two, so that the sign is decided in one place.

#ifndef VSG_STEPPING_TIMELINE_H
#define VSG_STEPPING_TIMELINE_H

namespace vsg::stepping {

inline double ref_to_src2(double ref_time_s, double delay_ms) {
    return ref_time_s - delay_ms / 1000.0;
}

inline double src2_to_ref(double src2_time_s, double delay_ms) {
    return src2_time_s + delay_ms / 1000.0;
}

} // namespace vsg::stepping

#endif
