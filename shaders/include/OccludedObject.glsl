// An object that something stands in front of shows its outline once enough of
// it is hidden. Its samples are counted earlier in the frame: how many are
// hidden, then how many there are. The GPU leaves each count in passData[3].x
// of an entry, as a whole number. SceneRecordingSession::countHiddenSamples
// says where, and rule carries it: x = the first of the two entries, y = the
// share of hidden samples from which the object shows, z = the share from which
// it shows in full, or zero for an object that nobody counted.
float sampleCount(uint entry)
{
    return float(floatBitsToUint(drawInstances.instances[entry].passData[3].x));
}

float occludedObjectOpacity(vec4 rule)
{
    if (rule.z <= 0.0) {
        return 1.0;
    }
    uint first = uint(rule.x);
    float samples = sampleCount(first + 1);
    if (samples <= 0.0) {
        return 0.0;
    }
    return clamp((sampleCount(first) / samples - rule.y) /
        max(rule.z - rule.y, 0.0001), 0.0, 1.0);
}
