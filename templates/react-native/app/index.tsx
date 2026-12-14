import { useState } from "react";
import { AppRegistry, Pressable, StyleSheet, Text, View } from "react-native";

const waves = [
  { name: "Sine", color: "#62e6c2", sample: Math.sin },
  { name: "Square", color: "#ff966e", sample: (x: number) => Math.sign(Math.sin(x)) },
  { name: "Triangle", color: "#b6a0ff", sample: (x: number) => Math.asin(Math.sin(x)) * 2 / Math.PI },
];

function Signal() {
  const [wave, setWave] = useState(waves[0]);
  return (
    <View style={styles.screen}>
      <Text style={styles.title}>Signal</Text>
      <View style={styles.scope}>
        {Array.from({ length: 80 }, (_, i) => (
          <View key={i} style={{ width: 7, height: 16, borderRadius: 3, backgroundColor: wave.color,
            transform: [{ translateY: -88 * wave.sample((i + 0.5) * Math.PI / 20) }] }} />
        ))}
      </View>
      <View style={styles.row}>
        {waves.map((item) => (
          <Pressable key={item.name} onPress={() => setWave(item)}
            style={({ focused, pressed }) => [styles.button, focused && styles.focus,
              item === wave && { backgroundColor: item.color }, pressed && { opacity: 0.7 }]}>
            <Text style={[styles.label, item === wave && { color: "#10141d" }]}>{item.name}</Text>
          </Pressable>
        ))}
      </View>
      <Text style={styles.hint}>Move with the D-pad. Press A to change the waveform.</Text>
    </View>
  );
}

const styles = StyleSheet.create({
  screen: { flex: 1, alignItems: "center", justifyContent: "center", backgroundColor: "#10141d" },
  title: { color: "#ffffff", fontSize: 44, fontWeight: "700" },
  scope: { flexDirection: "row", alignItems: "center", height: 310, gap: 4 },
  row: { flexDirection: "row", gap: 18 },
  button: { width: 190, padding: 15, backgroundColor: "#242b38", borderWidth: 3, borderRadius: 14, borderColor: "transparent" },
  focus: { borderColor: "#ffffff" },
  label: { fontSize: 22, fontWeight: "600", textAlign: "center", color: "#ffffff" },
  hint: { marginTop: 32, fontSize: 19, color: "#a6b3c9" },
});

AppRegistry.registerComponent("signal", () => Signal);
