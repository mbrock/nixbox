import { useState } from "react";
import { TextInput as Input, type TextInputProps } from "react-native";
import { colors } from "../theme/colors";

// Unlike the composer, the pairing fields have no surrounding focus ring.
export function TextInput({ style, ...props }: TextInputProps) {
  const [focused, setFocused] = useState(false);
  return (
    <Input
      {...props}
      onFocus={() => setFocused(true)}
      onBlur={() => setFocused(false)}
      style={[style, focused && { borderColor: colors.focus }]}
    />
  );
}
