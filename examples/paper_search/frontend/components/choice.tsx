type ChoiceProps = {
  label: string;
  value: string;
  options: readonly string[];
  name?: (option: string) => string;
  disabled: boolean;
  onChange: (value: string) => void;
};

export function Choice({ label, value, options, name, disabled, onChange }: ChoiceProps) {
  return (
    <label className="choice">
      <span>{label}</span>
      <span className="choice-box">
        <select value={value} disabled={disabled} onChange={(event) => onChange(event.target.value)}>
          <option value="">Any</option>
          {options.map((option) => (
            <option key={option} value={option}>
              {name ? name(option) : option}
            </option>
          ))}
        </select>
        <svg viewBox="0 0 16 16" aria-hidden="true">
          <path d="m4 6 4 4 4-4" />
        </svg>
      </span>
    </label>
  );
}
